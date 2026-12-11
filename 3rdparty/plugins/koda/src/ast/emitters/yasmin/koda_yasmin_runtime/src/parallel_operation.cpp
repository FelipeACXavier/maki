#include "koda_yasmin/parallel_operation.h"

#include <algorithm>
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

ParallelOperation::ParallelOperation(std::vector<std::shared_ptr<IOperation>> branches)
{
  if (branches.empty())
    throw std::invalid_argument("KODA join requires at least one branch");
  for (auto& branch : branches)
  {
    if (!branch)
      throw std::invalid_argument("KODA join cannot contain null branches");
    mBranches.push_back(std::make_shared<LifecycleState>(std::move(branch)));
  }
  mEntered.resize(mBranches.size());
  mFinished.resize(mBranches.size());
  mResults.resize(mBranches.size(), Terminal::Next);
}

ParallelOperation::~ParallelOperation()
{
  (void)abort();
  if (mWorker.joinable() && mWorker.get_id() != std::this_thread::get_id())
    mWorker.join();
}

TriggerReply ParallelOperation::trigger(yasmin::Blackboard::SharedPtr bb, CompletionCallback completion)
{
  if (!bb || !completion)
    return TriggerReply::Failure;
  {
    std::lock_guard lock(mMutex);
    if (mRunning || mError)
      return TriggerReply::Failure;
  }
  if (mWorker.joinable())
    mWorker.join();
  {
    std::lock_guard lock(mMutex);
    mRunning = true;
    mCancel = false;
    mStopFailed = false;
    mStopping = false;
    std::fill(mEntered.begin(), mEntered.end(), false);
    std::fill(mFinished.begin(), mFinished.end(), false);
    std::fill(mResults.begin(), mResults.end(), Terminal::Next);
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
    mError = true;
    return TriggerReply::Failure;
  }
  return TriggerReply::Accepted;
}

AbortReply ParallelOperation::stopBranches()
{
  // Only one caller performs cleanup, while other abort callers wait until
  // the coordinator finishes. Never hold the coordinator lock while calling
  // a child abort() (callbacks may synchronously re-enter the coordinator).
  {
    std::unique_lock lock(mMutex);
    if (mStopping)
    {
      mChanged.wait(lock, [this] { return !mStopping; });
      return mStopFailed ? AbortReply::Failure : AbortReply::Success;
    }
    mStopping = true;
  }
  AbortReply aggregate = AbortReply::Success;
  for (std::size_t i = 0; i < mBranches.size(); ++i)
  {
    std::unique_lock lock(mMutex);
    // Avoid claiming cancellation of an Idle branch whose worker is about
    // to call trigger(). Entered is a launch barrier, not a phase check.
    mChanged.wait(lock, [this, i] { return mEntered[i] || mFinished[i] || !mRunning; });
    if (mFinished[i] || !mRunning)
      continue;
    auto state = mBranches[i];
    while (!mFinished[i] && state->phase() == Phase::Idle)
      mChanged.wait_for(lock, std::chrono::milliseconds(1));
    if (mFinished[i] || state->phase() == Phase::Idle)
      continue;
    lock.unlock();
    const auto reply = state->abort();
    if (reply == AbortReply::Failure)
      aggregate = AbortReply::Failure;
    else if (reply == AbortReply::Handling && aggregate != AbortReply::Failure)
      aggregate = AbortReply::Handling;
  }
  {
    std::lock_guard lock(mMutex);
    if (aggregate == AbortReply::Failure)
      mStopFailed = true;
    mStopping = false;
  }
  mChanged.notify_all();
  return aggregate;
}

void ParallelOperation::execute(yasmin::Blackboard::SharedPtr bb, CompletionCallback completion)
{
  std::vector<std::thread> workers;
  workers.reserve(mBranches.size());
  for (std::size_t i = 0; i < mBranches.size(); ++i)
  {
    workers.emplace_back([this, i, bb] {
      {
        std::lock_guard lock(mMutex);
        mEntered[i] = true;
      }
      mChanged.notify_all();
      Terminal result = Terminal::Fail;
      try { result = mBranches[i]->executeKoda(bb).terminal; }
      catch (...) { result = Terminal::Fail; }
      {
        std::lock_guard lock(mMutex);
        mResults[i] = result;
        mFinished[i] = true;
      }
      mChanged.notify_all();
    });
  }
  {
    std::unique_lock lock(mMutex);
    mChanged.wait(lock, [this] {
      for (bool entered : mEntered)
        if (!entered) return false;
      return true;
    });
  }

  bool needsStop = false;
  {
    std::unique_lock lock(mMutex);
    mChanged.wait(lock, [this] {
      if (mCancel) return true;
      for (std::size_t i = 0; i < mFinished.size(); ++i)
        if (mFinished[i] && mResults[i] != Terminal::Next) return true;
      for (bool finished : mFinished)
        if (!finished) return false;
      return true;
    });
    needsStop = mCancel;
    for (std::size_t i = 0; i < mFinished.size(); ++i)
      if (mFinished[i] && mResults[i] != Terminal::Next)
        needsStop = true;
  }
  if (needsStop)
    (void)stopBranches();
  for (auto& worker : workers)
    worker.join();

  Terminal result = Terminal::Next;
  {
    std::lock_guard lock(mMutex);
    if (mCancel)
      result = Terminal::Aborted;
    else
      for (Terminal child : mResults)
      {
        if (child == Terminal::Fail) { result = Terminal::Fail; break; }
        if (child == Terminal::Terminate) result = Terminal::Terminate;
        else if (child == Terminal::Aborted && result == Terminal::Next) result = Terminal::Fail;
      }
    if (mStopFailed) result = Terminal::Fail;
    mError = result == Terminal::Fail;
    mRunning = false;
  }
  mChanged.notify_all();
  completion(CompletionNotification{notification(result)});
}

AbortReply ParallelOperation::abort()
{
  {
    std::lock_guard lock(mMutex);
    if (!mRunning)
      return mError ? AbortReply::Failure : AbortReply::Success;
    mCancel = true;
  }
  mChanged.notify_all();
  const auto reply = stopBranches();
  if (reply != AbortReply::Success)
    return reply;
  std::unique_lock lock(mMutex);
  mChanged.wait(lock, [this] { return !mRunning; });
  return mError ? AbortReply::Failure : AbortReply::Success;
}

ResetReply ParallelOperation::reset()
{
  {
    std::lock_guard lock(mMutex);
    if (mRunning) return ResetReply::Failure;
  }
  if (mWorker.joinable()) mWorker.join();
  for (auto& state : mBranches)
    if (state->phase() == Phase::Error && state->reset() != ResetReply::Success)
      return ResetReply::Failure;
  std::lock_guard lock(mMutex);
  mError = false;
  mCancel = false;
  mStopFailed = false;
  return ResetReply::Success;
}
} // namespace koda::yasmin_runtime
