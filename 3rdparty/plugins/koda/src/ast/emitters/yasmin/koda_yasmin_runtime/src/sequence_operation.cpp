#include "koda_yasmin/sequence_operation.h"

#include <chrono>
#include <stdexcept>
#include <utility>

namespace koda::yasmin_runtime
{
SequenceOperation::SequenceOperation(std::vector<std::shared_ptr<LifecycleState>> steps)
  : mSteps(std::move(steps))
{
  for (const auto& step : mSteps)
    if (!step)
      throw std::invalid_argument("SequenceOperation cannot contain null states");
}

SequenceOperation::~SequenceOperation()
{
  // Consumers must stop executing before destroying the runtime graph.
  // Cancellation is best-effort if a capability's own abort blocks or fails.
  (void)abort();
  if (mWorker.joinable())
    mWorker.join();
}

TriggerReply SequenceOperation::trigger(yasmin::Blackboard::SharedPtr blackboard,
                                        CompletionCallback completion)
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
    mFinished = false;
    mCancel = false;
    mActive.reset();
    mAbortReply = AbortReply::Success;
  }
  try
  {
    mWorker = std::thread([this, blackboard = std::move(blackboard),
                           completion = std::move(completion)]() mutable {
      run(std::move(blackboard), std::move(completion));
    });
  }
  catch (...)
  {
    std::lock_guard lock(mMutex);
    mRunning = false;
    mFinished = true;
    mFailed = true;
    mChanged.notify_all();
    return TriggerReply::Failure;
  }
  return TriggerReply::Accepted;
}

void SequenceOperation::run(yasmin::Blackboard::SharedPtr blackboard, CompletionCallback completion)
{
  Completion result = Completion::Success;
  for (std::size_t i = 0; i < mSteps.size(); ++i)
  {
    {
      std::lock_guard lock(mMutex);
      if (mCancel)
      {
        result = mAbortReply == AbortReply::Failure ? Completion::Failure : Completion::Aborted;
        break;
      }
      mActive = i;
      mActiveGeneration = mSteps[i]->generation();
      mChanged.notify_all();
    }

    Terminal terminal = Terminal::Fail;
    try
    {
      terminal = mSteps[i]->executeKoda(blackboard).terminal;
    }
    catch (...) {}

    {
      std::lock_guard lock(mMutex);
      mActive.reset();
      mChanged.notify_all();
      if (terminal == Terminal::Fail)
      {
        result = Completion::Failure;
        break;
      }
      if (mCancel)
      {
        result = mAbortReply == AbortReply::Failure ? Completion::Failure : Completion::Aborted;
        break;
      }
      if (terminal == Terminal::Terminate)
      {
        result = Completion::Terminated;
        break;
      }
      if (terminal == Terminal::Aborted)
      {
        result = Completion::Aborted;
        break;
      }
    }
  }

  {
    std::lock_guard lock(mMutex);
    mFailed = result == Completion::Failure;
    mRunning = false;
    mFinished = true;
    mActive.reset();
    mChanged.notify_all();
  }
  completion(CompletionNotification{result});
}

AbortReply SequenceOperation::abort()
{
  std::unique_lock lock(mMutex);
  if (!mRunning)
    return mFailed ? AbortReply::Failure : AbortReply::Success;

  mCancel = true;
  const auto current = mActive;
  if (current)
  {
    // When the worker announced a new child, it may not have entered
    // executeKoda() yet. In that case do not report Success prematurely:
    // wait until the child becomes active or the worker finishes the step.
    const auto index = *current;
    while (mRunning && mActive && *mActive == index &&
           mSteps[index]->phase() == Phase::Idle &&
           mSteps[index]->generation() == mActiveGeneration)
      mChanged.wait_for(lock, std::chrono::milliseconds(1));

    if (mRunning && mActive && *mActive == index)
    {
      // Do not hold this mutex while the capability's abort runs: the
      // executing thread needs it to finish and signal the waiters.
      auto child = mSteps[index];
      lock.unlock();
      const auto reply = child->abort();
      lock.lock();
      mAbortReply = reply;
      if (reply == AbortReply::Failure) return AbortReply::Failure;
      if (reply == AbortReply::Handling) return AbortReply::Handling;
    }
  }
  mChanged.wait(lock, [this] { return mFinished; });
  return mFailed ? AbortReply::Failure : AbortReply::Success;
}

ResetReply SequenceOperation::reset()
{
  {
    std::lock_guard lock(mMutex);
    if (mRunning) return ResetReply::Failure;
  }
  if (mWorker.joinable()) mWorker.join();
  for (const auto& step : mSteps)
    if (step->phase() == Phase::Error && step->reset() != ResetReply::Success)
      return ResetReply::Failure;
  std::lock_guard lock(mMutex);
  mFailed = false;
  mCancel = false;
  return ResetReply::Success;
}

std::shared_ptr<LifecycleState> makeLifecycleSequence(
    std::vector<std::shared_ptr<LifecycleState>> steps)
{
  return std::make_shared<LifecycleState>(std::make_shared<SequenceOperation>(std::move(steps)));
}
} // namespace koda::yasmin_runtime
