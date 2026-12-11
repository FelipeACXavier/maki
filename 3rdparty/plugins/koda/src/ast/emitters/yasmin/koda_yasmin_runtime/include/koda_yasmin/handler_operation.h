#pragma once

#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include "koda_yasmin/lifecycle_state.h"

namespace koda::yasmin_runtime
{
// Interposes lifecycle-aware error and abort handlers around any IOperation.
// A successful error handler does not implicitly reset an Error child.
// A successful abort handler resumes with ordinary success (Next) by default.
class HandlerOperation final : public IOperation
{
public:
  HandlerOperation(std::shared_ptr<IOperation> primary,
                   std::shared_ptr<IOperation> onError = {},
                   std::shared_ptr<IOperation> onAbort = {});
  ~HandlerOperation() override;
  HandlerOperation(const HandlerOperation&) = delete;
  HandlerOperation& operator=(const HandlerOperation&) = delete;

  OperationKind kind() const noexcept override { return OperationKind::Composite; }
  TriggerReply trigger(yasmin::Blackboard::SharedPtr bb, CompletionCallback completion) override;
  AbortReply abort() override;
  ResetReply reset() override;

private:
  enum class Stage { Idle, Primary, ErrorHandler, AbortHandler };
  void execute(yasmin::Blackboard::SharedPtr bb, CompletionCallback completion);
  std::shared_ptr<LifecycleState> mPrimary;
  std::shared_ptr<LifecycleState> mOnError;
  std::shared_ptr<LifecycleState> mOnAbort;
  std::mutex mMutex;
  std::condition_variable mChanged;
  std::thread mWorker;
  Stage mStage = Stage::Idle;
  bool mRunning = false;
  bool mAbortRequested = false;
  bool mForceStopHandler = false;
  bool mAbortFailed = false;
  bool mFailed = false;
};
} // namespace koda::yasmin_runtime
