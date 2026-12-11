#include "koda_yasmin/composite_operations.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace koda::yasmin_runtime
{
namespace
{
Completion notification(Terminal terminal)
{
  switch (terminal)
  {
    case Terminal::Next: return Completion::Success;
    case Terminal::Terminate: return Completion::Terminated;
    case Terminal::Fail: return Completion::Failure;
    case Terminal::Aborted: return Completion::Aborted;
  }
  return Completion::Failure;
}
} // namespace

CompositeOperation::CompositeOperation(std::vector<OperationPtr> children)
{
  mChildren.reserve(children.size());
  for (auto& operation : children)
  {
    if (!operation)
      throw std::invalid_argument("CompositeOperation cannot contain null children");
    mChildren.push_back(std::make_shared<LifecycleState>(std::move(operation)));
  }
}

CompositeOperation::~CompositeOperation()
{
  stop();
}

void CompositeOperation::stop()
{
  (void)abort();
  if (mWorker.joinable() && mWorker.get_id() != std::this_thread::get_id())
    mWorker.join();
}

TriggerReply CompositeOperation::trigger(BlackboardPtr blackboard, CompletionCallback completion)
{
  if (!blackboard || !completion)
    return TriggerReply::Failure;
  {
    std::lock_guard lock(mMutex);
    if (mRunning || mFailed)
      return TriggerReply::Failure;
  }
  if (mWorker.joinable())
    mWorker.join();

  {
    std::lock_guard lock(mMutex);
    mRunning = true;
    mCancel = false;
    mAbortFailed = false;
    mActive.reset();
  }
  try
  {
    mWorker = std::thread([this, blackboard = std::move(blackboard),
                           completion = std::move(completion)]() mutable {
      executeWorker(std::move(blackboard), std::move(completion));
    });
  }
  catch (...)
  {
    std::lock_guard lock(mMutex);
    mFailed = true;
    mRunning = false;
    mChanged.notify_all();
    return TriggerReply::Failure;
  }
  return TriggerReply::Accepted;
}

void CompositeOperation::executeWorker(BlackboardPtr blackboard, CompletionCallback completion)
{
  ChildResult result;
  try
  {
    result = execute(std::move(blackboard));
  }
  catch (...)
  {
    result.terminal = Terminal::Fail;
  }
  {
    std::lock_guard lock(mMutex);
    if (mAbortFailed)
      result.terminal = Terminal::Fail;
    else if (mCancel)
      result.terminal = Terminal::Aborted;
    mFailed = result.terminal == Terminal::Fail;
    mActive.reset();
    mRunning = false;
    mChanged.notify_all();
  }
  completion(CompletionNotification{notification(result.terminal), {}, result.completedAt});
}

CompositeOperation::ChildResult CompositeOperation::executeChild(std::size_t index, const BlackboardPtr& blackboard)
{
  auto selected = child(index);
  {
    std::lock_guard lock(mMutex);
    if (mCancel)
      return {Terminal::Aborted, Clock::now()};
    mActive = index;
    mActiveGeneration = selected->generation();
    mChanged.notify_all();
  }
  ChildResult outcome;
  try
  {
    const auto run = selected->executeKoda(blackboard);
    outcome = {run.terminal, run.completedAt};
  }
  catch (...)
  {
    outcome = {Terminal::Fail, Clock::now()};
  }
  {
    std::lock_guard lock(mMutex);
    mActive.reset();
    if (mCancel && !mAbortFailed)
      outcome.terminal = Terminal::Aborted;
    if (mAbortFailed)
      outcome.terminal = Terminal::Fail;
    mChanged.notify_all();
  }
  return outcome;
}

std::shared_ptr<LifecycleState> CompositeOperation::child(std::size_t index) const
{
  return mChildren.at(index);
}

bool CompositeOperation::cancelled() const
{
  std::lock_guard lock(mMutex);
  return mCancel;
}

bool CompositeOperation::waitUntil(Clock::time_point instant)
{
  std::unique_lock lock(mMutex);
  return !mChanged.wait_until(lock, instant, [this] { return mCancel; });
}

AbortReply CompositeOperation::abortChild(std::optional<std::size_t> only)
{
  std::unique_lock lock(mMutex);
  if (!mRunning || !mActive || (only && *mActive != *only))
    return AbortReply::Success;
  const auto index = *mActive;
  const auto selected = mChildren[index];
  // The worker has announced the child, but may not yet have entered trigger().
  // Abort must not report SUCCESS on an Idle child that is about to start.
  while (mRunning && mActive && *mActive == index &&
         selected->phase() == Phase::Idle && selected->generation() == mActiveGeneration)
    mChanged.wait_for(lock, std::chrono::milliseconds(1));
  if (!mRunning || !mActive || *mActive != index)
    return AbortReply::Success;
  lock.unlock();
  const auto result = selected->abort();
  lock.lock();
  if (result == AbortReply::Failure)
    mAbortFailed = true;
  mChanged.notify_all();
  return result;
}

AbortReply CompositeOperation::interruptChild(std::size_t index)
{
  return abortChild(index);
}

AbortReply CompositeOperation::abort()
{
  {
    std::lock_guard lock(mMutex);
    if (!mRunning)
      return mFailed ? AbortReply::Failure : AbortReply::Success;
    mCancel = true;
    mChanged.notify_all();
  }
  const auto reply = abortChild(std::nullopt);
  if (reply != AbortReply::Success)
    return reply;
  std::unique_lock lock(mMutex);
  mChanged.wait(lock, [this] { return !mRunning; });
  return mAbortFailed || mFailed ? AbortReply::Failure : AbortReply::Success;
}

ResetReply CompositeOperation::reset()
{
  {
    std::lock_guard lock(mMutex);
    if (mRunning)
      return ResetReply::Failure;
  }
  if (mWorker.joinable())
    mWorker.join();
  for (const auto& step : mChildren)
    if (step->phase() == Phase::Error && step->reset() != ResetReply::Success)
      return ResetReply::Failure;
  std::lock_guard lock(mMutex);
  mFailed = false;
  mCancel = false;
  mAbortFailed = false;
  return ResetReply::Success;
}

SequenceOperation::SequenceOperation(std::vector<OperationPtr> steps)
  : CompositeOperation(steps), mCount(steps.size()) {}

CompositeOperation::ChildResult SequenceOperation::execute(BlackboardPtr bb)
{
  for (std::size_t index = 0; index < mCount; ++index)
  {
    auto outcome = executeChild(index, bb);
    if (outcome.terminal != Terminal::Next)
      return outcome;
  }
  return {Terminal::Next, Clock::now()};
}

ChoiceOperation::ChoiceOperation(std::vector<OperationChoiceBranch> branches, OperationPtr otherwise)
  : CompositeOperation([&] {
      std::vector<OperationPtr> children;
      for (const auto& branch : branches)
      {
        if (!branch.guard || !branch.body)
          throw std::invalid_argument("ChoiceOperation needs guards and branch bodies");
        children.push_back(branch.body);
      }
      if (otherwise) children.push_back(otherwise);
      return children;
    }()), mHasOtherwise(static_cast<bool>(otherwise))
{
  for (auto& branch : branches)
    mGuards.push_back(std::move(branch.guard));
}

CompositeOperation::ChildResult ChoiceOperation::execute(BlackboardPtr bb)
{
  for (std::size_t i = 0; i < mGuards.size(); ++i)
    if (mGuards[i](bb))
      return executeChild(i, bb);
  if (mHasOtherwise)
    return executeChild(mGuards.size(), bb);
  return {Terminal::Next, Clock::now()};
}

FlowOperation::FlowOperation(OperationPtr body, std::vector<DataBinding> inputs,
                             std::vector<DataBinding> outputs)
  : CompositeOperation({std::move(body)}), mInputs(std::move(inputs)), mOutputs(std::move(outputs)) {}

CompositeOperation::ChildResult FlowOperation::execute(BlackboardPtr bb)
{
  auto local = std::make_shared<yasmin::Blackboard>();
  // Task variables remain accessible to called flows, but flow argument slots
  // and temporary writes are isolated from the caller.
  for (const auto& key : bb->keys())
    local->copy_value_from(*bb, key, key);
  for (const auto& binding : mInputs)
    binding(bb, local);
  auto result = executeChild(0, local);
  if (result.terminal == Terminal::Next && !cancelled())
    for (const auto& binding : mOutputs)
      binding(local, bb);
  return result;
}

RepeatOperation::RepeatOperation(OperationPtr body, unsigned iterations, Clock::duration period)
  : CompositeOperation({std::move(body)}), mIterations(iterations), mPeriod(period)
{
  if (period < Clock::duration::zero())
    throw std::invalid_argument("RepeatOperation period must be nonnegative");
}

CompositeOperation::ChildResult RepeatOperation::execute(BlackboardPtr bb)
{
  auto next = Clock::now();
  for (unsigned index = 0; mIterations == 0 || index < mIterations; ++index)
  {
    if (!waitUntil(next))
      return {Terminal::Aborted, Clock::now()};
    const auto started = Clock::now();
    auto outcome = executeChild(0, bb);
    if (outcome.terminal != Terminal::Next)
      return outcome;
    next = started + mPeriod;
  }
  return {Terminal::Next, Clock::now()};
}

RetryOperation::RetryOperation(OperationPtr body, unsigned attempts)
  : CompositeOperation({std::move(body)}), mAttempts(attempts)
{
  if (mAttempts == 0)
    throw std::invalid_argument("retry 0 has no defined KODA semantics");
}

CompositeOperation::ChildResult RetryOperation::execute(BlackboardPtr bb)
{
  for (unsigned attempt = 0; attempt < mAttempts; ++attempt)
  {
    auto result = executeChild(0, bb);
    if (result.terminal != Terminal::Fail || cancelled() || attempt + 1 == mAttempts)
      return result;
    if (child(0)->reset() != ResetReply::Success)
      return {Terminal::Fail, Clock::now()};
    // Retry attempts must be separate dispatch opportunities.
    std::this_thread::yield();
  }
  return {Terminal::Fail, Clock::now()};
}

WithinOperation::WithinOperation(OperationPtr primary, OperationPtr fallback, Clock::duration deadline)
  : CompositeOperation({std::move(primary), std::move(fallback)}), mDeadline(deadline)
{
  if (mDeadline < Clock::duration::zero())
    throw std::invalid_argument("WithinOperation deadline must be nonnegative");
}

CompositeOperation::ChildResult WithinOperation::execute(BlackboardPtr bb)
{
  const auto end = Clock::now() + mDeadline;
  std::mutex watchMutex;
  std::condition_variable watchCv;
  bool done = false;
  bool timedOut = false;
  AbortReply abortReply = AbortReply::Success;
  std::thread watcher([&] {
    std::unique_lock lock(watchMutex);
    while (Clock::now() < end)
    {
      if (done || cancelled())
        return;
      watchCv.wait_until(lock, std::min(end, Clock::now() + std::chrono::milliseconds(5)));
    }
    if (done || cancelled())
      return;
    timedOut = true;
    lock.unlock();
    abortReply = interruptChild(0);
  });
  ChildResult primary;
  try
  {
    primary = executeChild(0, bb);
  }
  catch (...)
  {
    primary = {Terminal::Fail, Clock::now()};
  }
  {
    std::lock_guard lock(watchMutex);
    done = true;
  }
  watchCv.notify_all();
  watcher.join();

  if (cancelled())
    return {Terminal::Aborted, Clock::now()};
  if (primary.completedAt && *primary.completedAt <= end)
    return primary;
  if (!timedOut && Clock::now() <= end)
    return primary;
  if (abortReply == AbortReply::Failure)
    return {Terminal::Fail, Clock::now()};
  return executeChild(1, bb);
}

OutcomeOperation::OutcomeOperation(Terminal outcome) : mOutcome(outcome) {}
TriggerReply OutcomeOperation::trigger(BlackboardPtr, CompletionCallback)
{
  switch (mOutcome)
  {
    case Terminal::Next: return TriggerReply::Done;
    case Terminal::Terminate: return TriggerReply::Terminate;
    case Terminal::Fail: return TriggerReply::Failure;
    case Terminal::Aborted: return TriggerReply::Failure;
  }
  return TriggerReply::Failure;
}
} // namespace koda::yasmin_runtime
