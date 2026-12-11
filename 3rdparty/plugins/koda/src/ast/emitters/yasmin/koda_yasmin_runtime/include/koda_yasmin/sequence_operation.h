#pragma once

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "koda_yasmin/lifecycle_state.h"

namespace koda::yasmin_runtime
{
// A KODA composite operation for a sequence of capability calls.
// This is used where a control construct (repeat/retry/within) needs a
// single lifecycle-aware body rather than a bare yasmin::StateMachine.
//
// Unlike native YASMIN cancel_state(), abort() can report the KODA
// Success/Failure/Handling replies. Children have independent generations.
// This implementation deliberately supports capability-call children only;
// nested handlers, flow calls and parallel branches need their own composite
// operation implementations before they can be used as loop bodies.
class SequenceOperation final : public IOperation
{
public:
  explicit SequenceOperation(std::vector<std::shared_ptr<LifecycleState>> steps);
  ~SequenceOperation() override;

  SequenceOperation(const SequenceOperation&) = delete;
  SequenceOperation& operator=(const SequenceOperation&) = delete;

  OperationKind kind() const noexcept override { return OperationKind::Composite; }
  TriggerReply trigger(yasmin::Blackboard::SharedPtr blackboard, CompletionCallback completion) override;
  AbortReply abort() override;
  ResetReply reset() override;

private:
  void run(yasmin::Blackboard::SharedPtr blackboard, CompletionCallback completion);

  std::vector<std::shared_ptr<LifecycleState>> mSteps;
  std::mutex mMutex;
  std::condition_variable mChanged;
  std::thread mWorker;
  bool mRunning = false;
  bool mFinished = true;
  bool mCancel = false;
  bool mFailed = false;
  std::optional<std::size_t> mActive;
  std::uint64_t mActiveGeneration = 0;
  AbortReply mAbortReply = AbortReply::Success;
};

// Factory for generated loop/deadline bodies. A distinct SequenceOperation
// and LifecycleState are constructed for each call site.
std::shared_ptr<LifecycleState> makeLifecycleSequence(
    std::vector<std::shared_ptr<LifecycleState>> steps);
}  // namespace koda::yasmin_runtime
