#include "koda_yasmin/control_states.h"

#include <algorithm>
#include <future>
#include <stdexcept>
#include <thread>
#include <unordered_set>
#include <utility>

namespace koda::yasmin_runtime
{
namespace
{
std::string outcome(Terminal result)
{
  switch (result)
  {
    case Terminal::Next: return outcomes::Next;
    case Terminal::Terminate: return outcomes::Terminated;
    case Terminal::Fail: return outcomes::Failure;
    case Terminal::Aborted: return outcomes::Aborted;
  }
  return outcomes::Failure;
}

std::string invokeKoda(LifecycleState& child, const BlackboardPtr& bb)
{
  try { return outcome(child.executeKoda(bb).terminal); }
  catch (...) { return outcomes::Failure; }
}

ResetReply resetError(const std::shared_ptr<LifecycleState>& state)
{
  return state->phase() == Phase::Error ? state->reset() : ResetReply::Success;
}
} // namespace

ChoiceState::ChoiceState(std::vector<When> when, std::optional<std::string> otherwise)
  : yasmin::State([&] {
      yasmin::Outcomes labels = {outcomes::Next, outcomes::Failure, outcomes::Terminated, outcomes::Aborted};
      std::unordered_set<std::string> unique(labels.begin(), labels.end());
      for (const auto& option : when)
      {
        if (option.outcome.empty() || !option.condition || !unique.insert(option.outcome).second)
          throw std::invalid_argument("ChoiceState requires unique nonempty branch names and predicates");
        labels.insert(option.outcome);
      }
      if (otherwise)
      {
        if (otherwise->empty() || !unique.insert(*otherwise).second)
          throw std::invalid_argument("ChoiceState otherwise outcome must be unique");
        labels.insert(*otherwise);
      }
      return labels;
    }())
{
  mWhen = std::move(when);
  mOtherwise = std::move(otherwise);
}

std::string ChoiceState::execute(BlackboardPtr blackboard)
{
  try
  {
    for (const auto& branch : mWhen)
      if (branch.condition(blackboard))
        return branch.outcome;
    return mOtherwise.value_or(outcomes::Next);
  }
  catch (...) { return outcomes::Failure; }
}

FlowCallState::FlowCallState(std::shared_ptr<yasmin::State> flow, std::vector<DataBinding> inputs,
                             std::vector<DataBinding> outputs)
  : yasmin::State({outcomes::Next, outcomes::Terminated, outcomes::Failure, outcomes::Aborted}),
    mFlow(std::move(flow)), mInputs(std::move(inputs)), mOutputs(std::move(outputs))
{
  if (!mFlow)
    throw std::invalid_argument("FlowCallState requires nested flow");
}

std::string FlowCallState::execute(BlackboardPtr blackboard)
{
  if (!blackboard)
    return outcomes::Failure;
  try
  {
    // Fresh storage for each invocation prevents accidental variable leakage
    // between repeated and nested flow calls.
    auto local = std::make_shared<yasmin::Blackboard>();
    for (const auto& key : blackboard->keys())
      local->copy_value_from(*blackboard, key, key);
    for (const auto& bind : mInputs)
      bind(blackboard, local);
    const auto result = (*mFlow)(local);
    if (result == outcomes::Next)
      for (const auto& bind : mOutputs)
        bind(local, blackboard);
    return result;
  }
  catch (...) { return outcomes::Failure; }
}

void FlowCallState::cancel_state()
{
  mFlow->cancel_state();
}

RetryState::RetryState(std::shared_ptr<LifecycleState> body, unsigned attempts)
  : yasmin::State({outcomes::Next, outcomes::Terminated, outcomes::Failure, outcomes::Aborted}),
    mBody(std::move(body)), mAttempts(attempts)
{
  if (!mBody || !mAttempts)
    throw std::invalid_argument("RetryState requires a body and at least one attempt (retry 0 undefined)");
}

std::string RetryState::execute(BlackboardPtr blackboard)
{
  {
    std::lock_guard lock(mMutex);
    if (mRunning) throw std::logic_error("RetryState is single-flight");
    mRunning = true;
    mExecutingChild = false;
    mCancel = false;
  }
  const auto cleanup = [this] {
    std::lock_guard lock(mMutex);
    mRunning = false;
    mExecutingChild = false;
    mChanged.notify_all();
  };
  try
  {
    for (unsigned attempt = 0; attempt < mAttempts; ++attempt)
    {
      {
        std::lock_guard lock(mMutex);
        if (mCancel) { mRunning = false; mChanged.notify_all(); return outcomes::Aborted; }
        mExecutingChild = true;
      }
      const auto result = invokeKoda(*mBody, blackboard);
      {
        std::lock_guard lock(mMutex);
        mExecutingChild = false;
      }
      if (result != outcomes::Failure)
      {
        cleanup();
        return result;
      }
      {
        std::lock_guard lock(mMutex);
        if (mCancel) { mRunning = false; mChanged.notify_all(); return outcomes::Failure; }
      }
      if (attempt + 1 == mAttempts)
      {
        cleanup();
        return outcomes::Failure;
      }
      if (mBody->reset() != ResetReply::Success)
      {
        cleanup();
        return outcomes::Failure;
      }
      // A retry is a new dispatch opportunity, not recursive trigger() inside
      // the child's failure completion callback.
      std::this_thread::yield();
    }
  }
  catch (...)
  {
    cleanup();
    return outcomes::Failure;
  }
  cleanup();
  return outcomes::Failure;
}

AbortReply RetryState::abort()
{
  std::unique_lock lock(mMutex);
  mCancel = true;
  if (mBody->phase() == Phase::Error) return AbortReply::Failure;
  const auto reply = mRunning && mExecutingChild ? mBody->abort() : AbortReply::Success;
  if (reply == AbortReply::Success)
    mChanged.wait(lock, [this] { return !mRunning; });
  return reply;
}

void RetryState::cancel_state() { (void)abort(); }
ResetReply RetryState::reset() { return resetError(mBody); }

RepeatState::RepeatState(std::shared_ptr<LifecycleState> body, unsigned iterations,
                         std::chrono::steady_clock::duration period)
  : yasmin::State({outcomes::Next, outcomes::Terminated, outcomes::Failure, outcomes::Aborted}),
    mBody(std::move(body)), mIterations(iterations), mPeriod(period)
{
  if (!mBody || period < std::chrono::steady_clock::duration::zero())
    throw std::invalid_argument("RepeatState needs a body and a nonnegative period");
}

std::string RepeatState::execute(BlackboardPtr blackboard)
{
  using Clock = std::chrono::steady_clock;
  {
    std::lock_guard lock(mMutex);
    if (mRunning) throw std::logic_error("RepeatState is single-flight");
    mRunning = true;
    mCancel = false;
    mExecutingChild = false;
  }
  const auto cleanup = [this] {
    std::lock_guard lock(mMutex);
    mRunning = false;
    mExecutingChild = false;
    mChanged.notify_all();
  };
  try
  {
    auto nextStart = Clock::now();
    for (unsigned index = 0; mIterations == 0 || index < mIterations; ++index)
    {
      {
        std::unique_lock lock(mMutex);
        if (mChanged.wait_until(lock, nextStart, [this] { return mCancel; }))
        {
          mRunning = false;
          mExecutingChild = false;
          mChanged.notify_all();
          return outcomes::Aborted;
        }
        mExecutingChild = true;
      }
      const auto started = Clock::now();
      const auto result = invokeKoda(*mBody, blackboard);
      {
        std::lock_guard lock(mMutex);
        mExecutingChild = false;
      }
      if (result != outcomes::Next)
      {
        cleanup();
        return result;
      }
      nextStart = started + mPeriod;
    }
  }
  catch (...)
  {
    cleanup();
    return outcomes::Failure;
  }
  cleanup();
  return outcomes::Next;
}

AbortReply RepeatState::abort()
{
  std::unique_lock lock(mMutex);
  mCancel = true;
  mChanged.notify_all();
  if (mBody->phase() == Phase::Error) return AbortReply::Failure;
  const auto reply = mRunning && mExecutingChild ? mBody->abort() : AbortReply::Success;
  if (reply == AbortReply::Success)
    mChanged.wait(lock, [this] { return !mRunning; });
  return reply;
}

void RepeatState::cancel_state() { (void)abort(); }
ResetReply RepeatState::reset() { return resetError(mBody); }

WithinState::WithinState(std::shared_ptr<LifecycleState> primary, std::shared_ptr<LifecycleState> fallback,
                         std::chrono::steady_clock::duration deadline)
  : yasmin::State({outcomes::Next, outcomes::Terminated, outcomes::Failure, outcomes::Aborted}),
    mPrimary(std::move(primary)), mFallback(std::move(fallback)), mDeadline(deadline)
{
  if (!mPrimary || !mFallback || deadline < std::chrono::steady_clock::duration::zero())
    throw std::invalid_argument("WithinState requires two branches and nonnegative deadline");
}

std::string WithinState::execute(BlackboardPtr blackboard)
{
  using Clock = std::chrono::steady_clock;
  {
    std::lock_guard lock(mMutex);
    if (mRunning) throw std::logic_error("WithinState is single-flight");
    mRunning = true;
    mInFallback = false;
    mCancel = false;
  }
  auto clear = [this] {
    std::lock_guard lock(mMutex);
    mRunning = false;
    mInFallback = false;
    mChanged.notify_all();
  };
  try
  {
    const auto targetTime = Clock::now() + mDeadline;
    std::mutex completedMutex;
    std::condition_variable completedCv;
    bool finished = false;
    Clock::time_point finishedAt{};
    std::string primaryOutcome;

    std::thread worker([&] {
      bool cancelled;
      {
        std::lock_guard lock(mMutex);
        cancelled = mCancel;
      }
      std::string result = outcomes::Aborted;
      auto occurredAt = Clock::now();
      if (!cancelled)
      {
        try
        {
          const auto run = mPrimary->executeKoda(blackboard);
          result = outcome(run.terminal);
          occurredAt = run.completedAt.value_or(Clock::now());
        }
        catch (...) { result = outcomes::Failure; }
      }
      {
        std::lock_guard lock(completedMutex);
        finishedAt = occurredAt;
        primaryOutcome = result;
        finished = true;
      }
      completedCv.notify_all();
    });
    // Always join worker (including exception paths below), never detach
    // a thread that touches the current state or child blackboard.
    {
      std::unique_lock lock(completedMutex);
      completedCv.wait_until(lock, targetTime, [&] { return finished; });
    }
    bool timely;
    {
      std::lock_guard lock(completedMutex);
      timely = finished && finishedAt <= targetTime;
    }
    if (timely)
    {
      worker.join();
      clear();
      return primaryOutcome;
    }

    // When the deadline occurs after normal completion, do not abort a
    // completed primary, and never run fallback for a timely completion.
    AbortReply aborted = AbortReply::Success;
    if (mPrimary->phase() == Phase::Running || mPrimary->phase() == Phase::Starting || mPrimary->phase() == Phase::Handling)
      aborted = mPrimary->abort();

    worker.join();
    if (aborted == AbortReply::Failure || primaryOutcome == outcomes::Failure)
    {
      clear();
      return outcomes::Failure;
    }
    {
      std::lock_guard lock(mMutex);
      if (mCancel)
      {
        mRunning = false;
        mInFallback = false;
        mChanged.notify_all();
        return outcomes::Aborted;
      }
      mInFallback = true;
    }
    const auto fallbackOutcome = invokeKoda(*mFallback, blackboard);
    clear();
    return fallbackOutcome;
  }
  catch (...)
  {
    clear();
    return outcomes::Failure;
  }
}

AbortReply WithinState::abort()
{
  std::unique_lock lock(mMutex);
  mCancel = true;
  const auto reply = !mRunning ? AbortReply::Success : (mInFallback ? mFallback->abort() : mPrimary->abort());
  if (reply == AbortReply::Success)
    mChanged.wait(lock, [this] { return !mRunning; });
  return reply;
}

void WithinState::cancel_state() { (void)abort(); }
ResetReply WithinState::reset()
{
  if (resetError(mPrimary) != ResetReply::Success) return ResetReply::Failure;
  return resetError(mFallback);
}

} // namespace koda::yasmin_runtime
