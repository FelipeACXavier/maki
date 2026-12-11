#include "koda_yasmin/handler_operation.h"

#include <chrono>
#include <stdexcept>
#include <utility>

namespace koda::yasmin_runtime
{
namespace
{
Completion notification(Terminal result)
{
  switch (result)
  {
    case Terminal::Next: return Completion::Success;
    case Terminal::Terminate: return Completion::Terminated;
    case Terminal::Aborted: return Completion::Aborted;
    case Terminal::Fail: return Completion::Failure;
  }
  return Completion::Failure;
}
}

HandlerOperation::HandlerOperation(std::shared_ptr<IOperation> primary,
                                   std::shared_ptr<IOperation> onError,
                                   std::shared_ptr<IOperation> onAbort)
{
  if (!primary) throw std::invalid_argument("HandlerOperation requires a primary operation");
  mPrimary = std::make_shared<LifecycleState>(std::move(primary));
  if (onError) mOnError = std::make_shared<LifecycleState>(std::move(onError));
  if (onAbort) mOnAbort = std::make_shared<LifecycleState>(std::move(onAbort));
}

HandlerOperation::~HandlerOperation()
{
  (void)abort();
  if (mWorker.joinable() && mWorker.get_id() != std::this_thread::get_id())
    mWorker.join();
}

TriggerReply HandlerOperation::trigger(yasmin::Blackboard::SharedPtr bb, CompletionCallback completion)
{
  if (!bb || !completion) return TriggerReply::Failure;
  {
    std::lock_guard lock(mMutex);
    if (mRunning || mFailed) return TriggerReply::Failure;
  }
  if (mWorker.joinable()) mWorker.join();
  {
    std::lock_guard lock(mMutex);
    mStage = Stage::Primary;
    mRunning = true;
    mAbortRequested = false;
    mForceStopHandler = false;
    mAbortFailed = false;
  }
  try
  {
    mWorker = std::thread([this, bb = std::move(bb), completion = std::move(completion)]() mutable {
      execute(std::move(bb), std::move(completion));
    });
  }
  catch (...)
  {
    std::lock_guard lock(mMutex);
    mRunning = false;
    mFailed = true;
    mStage = Stage::Idle;
    return TriggerReply::Failure;
  }
  return TriggerReply::Accepted;
}

void HandlerOperation::execute(yasmin::Blackboard::SharedPtr bb, CompletionCallback completion)
{
  Terminal result = Terminal::Fail;
  try
  {
    const auto primary = mPrimary->executeKoda(bb);
    bool interrupted;
    bool failedAbort;
    {
      std::lock_guard lock(mMutex);
      interrupted = mAbortRequested;
      failedAbort = mAbortFailed;
    }
    if (failedAbort)
      result = Terminal::Fail;
    else if (interrupted)
    {
      if (primary.terminal == Terminal::Fail)
        result = Terminal::Fail;
      else if (mOnAbort)
      {
        {
          std::lock_guard lock(mMutex);
          mStage = Stage::AbortHandler;
        }
        mChanged.notify_all();
        result = mOnAbort->executeKoda(bb).terminal;
        // The default abort-handler disposition is Continue.
        // Explicit success (Terminate) and failure propagate unchanged.
        bool forced;
        {
          std::lock_guard lock(mMutex);
          forced = mForceStopHandler;
        }
        if (forced && result != Terminal::Fail) result = Terminal::Aborted;
      }
      else
        result = Terminal::Aborted;
    }
    else if (primary.terminal == Terminal::Fail && mOnError)
    {
      {
        std::lock_guard lock(mMutex);
        mStage = Stage::ErrorHandler;
      }
      mChanged.notify_all();
      const auto handler = mOnError->executeKoda(bb);
      // A successful handler is not an implicit reset of the failed child.
      result = handler.terminal == Terminal::Fail || mPrimary->phase() == Phase::Error
        ? Terminal::Fail : handler.terminal;
    }
    else
      result = primary.terminal;
  }
  catch (...) { result = Terminal::Fail; }
  {
    std::lock_guard lock(mMutex);
    if (mAbortFailed) result = Terminal::Fail;
    mFailed = result == Terminal::Fail;
    mRunning = false;
    mStage = Stage::Idle;
  }
  mChanged.notify_all();
  completion(CompletionNotification{notification(result)});
}

AbortReply HandlerOperation::abort()
{
  Stage stage;
  std::shared_ptr<LifecycleState> target;
  {
    std::unique_lock lock(mMutex);
    if (!mRunning) return mFailed ? AbortReply::Failure : AbortReply::Success;
    stage = mStage;
    if (stage == Stage::Primary) {
      mAbortRequested = true;
      target = mPrimary;
    } else {
      mForceStopHandler = true;
      target = stage == Stage::ErrorHandler ? mOnError : mOnAbort;
    }
  }
  if (!target) return AbortReply::Handling;
  // The worker may not have entered the selected state yet.
  while (target->phase() == Phase::Idle)
  {
    std::unique_lock lock(mMutex);
    if (!mRunning || mStage != stage) return AbortReply::Handling;
    mChanged.wait_for(lock, std::chrono::milliseconds(1));
  }
  const auto reply = target->abort();
  if (reply == AbortReply::Failure)
  {
    std::lock_guard lock(mMutex);
    mAbortFailed = true;
  }
  mChanged.notify_all();
  // Even if the primary stopped, the wrapper still owes handler completion.
  return reply == AbortReply::Failure ? AbortReply::Failure : AbortReply::Handling;
}

ResetReply HandlerOperation::reset()
{
  {
    std::lock_guard lock(mMutex);
    if (mRunning) return ResetReply::Failure;
  }
  if (mWorker.joinable()) mWorker.join();
  for (auto& child : {mPrimary, mOnError, mOnAbort})
    if (child && child->phase() == Phase::Error && child->reset() != ResetReply::Success)
      return ResetReply::Failure;
  std::lock_guard lock(mMutex);
  mFailed = false;
  mAbortFailed = false;
  return ResetReply::Success;
}
} // namespace koda::yasmin_runtime
