#include "koda_yasmin/lifecycle_state.h"

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace koda::yasmin_runtime
{
namespace
{
std::string toOutcome(Terminal terminal)
{
  switch (terminal)
  {
    case Terminal::Next: return outcomes::Next;
    case Terminal::Terminate: return outcomes::Terminated;
    case Terminal::Fail: return outcomes::Failure;
    case Terminal::Aborted: return outcomes::Aborted;
  }
  throw std::logic_error("Unknown KODA terminal outcome");
}

bool validTrigger(OperationKind kind, TriggerReply reply)
{
  switch (kind)
  {
    case OperationKind::AsyncAction: return reply == TriggerReply::Accepted || reply == TriggerReply::Failure;
    case OperationKind::SyncService: return reply == TriggerReply::Done || reply == TriggerReply::Failure;
    case OperationKind::Composite: return true;
  }
  return false;
}

bool validAbort(OperationKind kind, AbortReply reply)
{
  return kind == OperationKind::Composite || reply != AbortReply::Handling;
}
}  // namespace

struct LifecycleState::Shared
{
  mutable std::mutex mutex;
  std::condition_variable changed;
  Phase phase = Phase::Idle;
  std::uint64_t generation = 0;
  bool active = false;
  bool abortInFlight = false;
  bool resetInFlight = false;
  std::optional<TriggerReply> triggerReply;
  std::optional<CompletionNotification> earlyCompletion;
  std::optional<CompletionNotification> duringAbort;
  std::optional<RunResult> terminal;
  std::optional<RunResult> lastRun;
  std::optional<AbortReply> lastAbort;
  std::string error;

  // All functions below are called under mutex.
  void finish(Terminal outcome, std::optional<Completion> notification = std::nullopt)
  {
    if (terminal)
      return;

    phase = (outcome == Terminal::Fail) ? Phase::Error : Phase::Idle;
    terminal = RunResult{generation, *triggerReply, outcome, notification, std::chrono::steady_clock::now()};
    changed.notify_all();
  }

  void complete(CompletionNotification notice)
  {
    if (terminal)
      return;
    const auto timestamp = notice.occurredAt.value_or(std::chrono::steady_clock::now());

    if (notice.kind == Completion::Success && notice.commit)
    {
      try
      {
        notice.commit();
      }
      catch (const std::exception& e)
      {
        error = e.what();
        finish(Terminal::Fail, notice.kind);
        return;
      }
      catch (...)
      {
        error = "Capability result commit threw an unknown exception";
        finish(Terminal::Fail, notice.kind);
        return;
      }
    }

    switch (notice.kind)
    {
      case Completion::Success: finish(Terminal::Next, notice.kind); break;
      case Completion::Failure: finish(Terminal::Fail, notice.kind); break;
      case Completion::Terminated: finish(Terminal::Terminate, notice.kind); break;
      case Completion::Aborted: finish(Terminal::Aborted, notice.kind); break;
    }
    if (terminal)
      terminal->completedAt = timestamp;
  }

  void receive(std::uint64_t notificationGeneration, CompletionNotification notice)
  {
    if (!notice.occurredAt)
      notice.occurredAt = std::chrono::steady_clock::now();
    std::lock_guard lock(mutex);
    if (notificationGeneration != generation || !active || terminal)
      return;

    if (phase == Phase::Starting)
    {
      if (!earlyCompletion)
        earlyCompletion = std::move(notice);
    }
    else if (abortInFlight)
    {
      if (!duringAbort)
        duringAbort = std::move(notice);
    }
    else if (phase == Phase::Running || phase == Phase::Handling)
    {
      complete(std::move(notice));
    }
  }
};

LifecycleState::LifecycleState(std::shared_ptr<IOperation> operation)
  : yasmin::State({outcomes::Next, outcomes::Terminated, outcomes::Failure, outcomes::Aborted}),
    mOperation(std::move(operation)), mShared(std::make_shared<Shared>())
{
  if (!mOperation)
    throw std::invalid_argument("LifecycleState requires a capability operation");
}

LifecycleState::~LifecycleState() = default;

RunResult LifecycleState::executeKoda(yasmin::Blackboard::SharedPtr blackboard)
{
  if (!blackboard)
    throw std::invalid_argument("LifecycleState requires a blackboard");

  const auto shared = mShared;
  std::uint64_t invocation;
  {
    std::lock_guard lock(shared->mutex);
    if (shared->active || shared->resetInFlight || shared->phase != Phase::Idle)
      throw std::logic_error("Cannot trigger a non-Idle KODA operation; reset after failure");

    shared->active = true;
    shared->phase = Phase::Starting;
    shared->triggerReply.reset();
    shared->earlyCompletion.reset();
    shared->duringAbort.reset();
    shared->terminal.reset();
    shared->lastAbort.reset();
    shared->error.clear();
    invocation = ++shared->generation;
  }

  // Weak ownership lets late ROS callbacks safely outlive this adapter.
  std::weak_ptr<Shared> weak = shared;
  auto completion = [weak, invocation](CompletionNotification notice) {
    if (const auto state = weak.lock())
      state->receive(invocation, std::move(notice));
  };

  TriggerReply reply = TriggerReply::Failure;
  std::string triggerError;
  try
  {
    reply = mOperation->trigger(blackboard, std::move(completion));
  }
  catch (const std::exception& e)
  {
    triggerError = e.what();
  }
  catch (...)
  {
    triggerError = "Capability trigger threw an unknown exception";
  }

  std::unique_lock lock(shared->mutex);
  shared->triggerReply = reply;
  if (!triggerError.empty())
  {
    shared->error = std::move(triggerError);
    shared->finish(Terminal::Fail);
  }
  else if (!validTrigger(mOperation->kind(), reply))
  {
    shared->error = "Capability trigger reply violates its declared operation kind";
    shared->finish(Terminal::Fail);
  }
  else
  {
    switch (reply)
    {
      case TriggerReply::Done: shared->finish(Terminal::Next); break;
      case TriggerReply::Terminate: shared->finish(Terminal::Terminate); break;
      case TriggerReply::Failure: shared->finish(Terminal::Fail); break;
      case TriggerReply::Accepted:
        shared->phase = Phase::Running;
        if (shared->earlyCompletion)
        {
          auto early = std::move(*shared->earlyCompletion);
          shared->earlyCompletion.reset();
          shared->complete(std::move(early));
        }
        break;
    }
  }
  shared->earlyCompletion.reset();
  shared->changed.notify_all(); // unblock abort() requests made during trigger().
  shared->changed.wait(lock, [&] { return shared->terminal.has_value(); });

  const auto result = *shared->terminal;
  shared->lastRun = result;
  shared->active = false;
  shared->changed.notify_all();
  return result;
}

std::string LifecycleState::execute(yasmin::Blackboard::SharedPtr blackboard)
{
  return toOutcome(executeKoda(std::move(blackboard)).terminal);
}

AbortReply LifecycleState::abort()
{
  const auto shared = mShared;
  {
    std::unique_lock lock(shared->mutex);
    // Never call a capability's abort() until its trigger reply is known.
    shared->changed.wait(lock, [&] { return shared->phase != Phase::Starting && !shared->abortInFlight; });
    if (shared->phase == Phase::Idle)
      return AbortReply::Success;
    if (shared->phase == Phase::Error || shared->resetInFlight)
      return AbortReply::Failure;

    shared->abortInFlight = true;
    shared->duringAbort.reset();
  }

  AbortReply reply = AbortReply::Failure;
  std::string error;
  try
  {
    reply = mOperation->abort();
  }
  catch (const std::exception& e)
  {
    error = e.what();
  }
  catch (...)
  {
    error = "Capability abort threw an unknown exception";
  }

  std::lock_guard lock(shared->mutex);
  if (!validAbort(mOperation->kind(), reply))
  {
    error = "Primitive capability returned HANDLING from abort";
    reply = AbortReply::Failure;
  }
  if (!error.empty())
    shared->error = std::move(error);

  shared->lastAbort = reply;
  shared->abortInFlight = false;
  switch (reply)
  {
    case AbortReply::Success:
      // A composite can complete its abort handler synchronously and emit a
      // separate KODA SUCCESS/TERMINATED/FAILURE notification in the same
      // operation. Preserve that control disposition; do not mistake the
      // abort reply itself for a completion event. Primitive aborts have no
      // such notification and resolve to Aborted.
      if (mOperation->kind() == OperationKind::Composite && shared->duringAbort)
      {
        auto pending = std::move(*shared->duringAbort);
        shared->complete(std::move(pending));
      }
      else
      {
        shared->finish(Terminal::Aborted);
      }
      break;
    case AbortReply::Failure:
      shared->finish(Terminal::Fail);
      break;
    case AbortReply::Handling:
      shared->phase = Phase::Handling;
      if (shared->duringAbort)
      {
        auto pending = std::move(*shared->duringAbort);
        shared->complete(std::move(pending));
      }
      break;
  }
  shared->duringAbort.reset();
  shared->changed.notify_all();
  return reply;
}

ResetReply LifecycleState::reset()
{
  const auto shared = mShared;
  {
    std::lock_guard lock(shared->mutex);
    if (shared->phase == Phase::Idle && !shared->active && !shared->resetInFlight)
      return ResetReply::Success;
    if (shared->phase != Phase::Error || shared->active || shared->resetInFlight)
      return ResetReply::Failure;
    shared->resetInFlight = true;
  }

  ResetReply reply = ResetReply::Failure;
  std::string error;
  try
  {
    reply = mOperation->reset();
  }
  catch (const std::exception& e)
  {
    error = e.what();
  }
  catch (...)
  {
    error = "Capability reset threw an unknown exception";
  }

  std::lock_guard lock(shared->mutex);
  if (!error.empty())
    shared->error = std::move(error);
  if (reply == ResetReply::Success)
    shared->phase = Phase::Idle;
  shared->resetInFlight = false;
  shared->changed.notify_all();
  return reply;
}

void LifecycleState::cancel_state()
{
  // Do NOT call yasmin::State::cancel_state(): its CANCELED flag cannot
  // represent a composite whose abort returns Handling and later resumes.
  // KODA's abort reply remains separately accessible through abort().
  (void)abort();
}

Phase LifecycleState::phase() const
{
  std::lock_guard lock(mShared->mutex);
  return mShared->phase;
}

std::uint64_t LifecycleState::generation() const
{
  std::lock_guard lock(mShared->mutex);
  return mShared->generation;
}

std::optional<RunResult> LifecycleState::lastRun() const
{
  std::lock_guard lock(mShared->mutex);
  return mShared->lastRun;
}

std::optional<AbortReply> LifecycleState::lastAbort() const
{
  std::lock_guard lock(mShared->mutex);
  return mShared->lastAbort;
}

std::string LifecycleState::lastError() const
{
  std::lock_guard lock(mShared->mutex);
  return mShared->error;
}
}  // namespace koda::yasmin_runtime
