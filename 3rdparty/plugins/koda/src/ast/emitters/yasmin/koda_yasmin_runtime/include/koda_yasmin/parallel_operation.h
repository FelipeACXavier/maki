#pragma once

#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "koda_yasmin/lifecycle_state.h"

namespace koda::yasmin_runtime
{
// Parallel KODA join. All branches are started, even if an earlier branch
// fails synchronously. A failure/termination stops outstanding siblings.
// This coordinator intentionally does not reuse CompositeOperation's
// single-active-child cancellation mechanism.
class ParallelOperation final : public IOperation
{
public:
  explicit ParallelOperation(std::vector<std::shared_ptr<IOperation>> branches);
  ~ParallelOperation() override;
  ParallelOperation(const ParallelOperation&) = delete;
  ParallelOperation& operator=(const ParallelOperation&) = delete;

  OperationKind kind() const noexcept override { return OperationKind::Composite; }
  TriggerReply trigger(yasmin::Blackboard::SharedPtr blackboard, CompletionCallback completion) override;
  AbortReply abort() override;
  ResetReply reset() override;

private:
  void execute(yasmin::Blackboard::SharedPtr blackboard, CompletionCallback completion);
  AbortReply stopBranches();
  std::vector<std::shared_ptr<LifecycleState>> mBranches;
  mutable std::mutex mMutex;
  std::condition_variable mChanged;
  std::thread mWorker;
  bool mRunning = false;
  bool mCancel = false;
  bool mError = false;
  bool mStopFailed = false;
  bool mStopping = false;
  std::vector<bool> mEntered;
  std::vector<bool> mFinished;
  std::vector<Terminal> mResults;
};
} // namespace koda::yasmin_runtime
