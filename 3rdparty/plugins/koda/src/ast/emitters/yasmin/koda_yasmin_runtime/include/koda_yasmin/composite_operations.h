#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "koda_yasmin/data_binding.h"
#include "koda_yasmin/lifecycle_state.h"

namespace koda::yasmin_runtime
{
using OperationPtr = std::shared_ptr<IOperation>;

// Common single-flight executor for KODA composite operations. Child operations
// are themselves IOperation instances; no parent needs to know the type of its
// children. This layer is independent of ROS and of a particular YASMIN graph.
//
// IMPORTANT: the threaded executor returns ACCEPTED for composite execution.
// Full KODA synchronous macrostep/reply equivalence still requires an event-
// driven dispatcher (the original state-level implementations had that gap too).
class CompositeOperation : public IOperation
{
public:
  explicit CompositeOperation(std::vector<OperationPtr> children);
  ~CompositeOperation() override;
  CompositeOperation(const CompositeOperation&) = delete;
  CompositeOperation& operator=(const CompositeOperation&) = delete;

  OperationKind kind() const noexcept final { return OperationKind::Composite; }
  TriggerReply trigger(BlackboardPtr blackboard, CompletionCallback completion) final;
  AbortReply abort() final;
  ResetReply reset() final;

protected:
  using Clock = std::chrono::steady_clock;
  struct ChildResult
  {
    Terminal terminal = Terminal::Fail;
    std::optional<Clock::time_point> completedAt;
  };

  virtual ChildResult execute(BlackboardPtr blackboard) = 0;
  ChildResult executeChild(std::size_t index, const BlackboardPtr& blackboard);
  AbortReply interruptChild(std::size_t index); // timeout cancellation, not external abort
  bool cancelled() const;
  bool waitUntil(Clock::time_point instant);    // false when aborted
  std::shared_ptr<LifecycleState> child(std::size_t index) const;
  void stop(); // derived destructor must stop workers before its members die

private:
  void executeWorker(BlackboardPtr blackboard, CompletionCallback completion);
  AbortReply abortChild(std::optional<std::size_t> only);

  std::vector<std::shared_ptr<LifecycleState>> mChildren;
  mutable std::mutex mMutex;
  std::condition_variable mChanged;
  std::thread mWorker;
  bool mRunning = false;
  bool mFailed = false;
  bool mCancel = false;
  bool mAbortFailed = false;
  std::optional<std::size_t> mActive;
  std::uint64_t mActiveGeneration = 0;
};

class SequenceOperation final : public CompositeOperation
{
public:
  ~SequenceOperation() override { stop(); }
  explicit SequenceOperation(std::vector<OperationPtr> steps);
private:
  ChildResult execute(BlackboardPtr blackboard) override;
  std::size_t mCount;
};

struct OperationChoiceBranch
{
  Predicate guard;
  OperationPtr body;
};

class ChoiceOperation final : public CompositeOperation
{
public:
  ~ChoiceOperation() override { stop(); }
  ChoiceOperation(std::vector<OperationChoiceBranch> branches, OperationPtr otherwise = {});
private:
  ChildResult execute(BlackboardPtr blackboard) override;
  std::vector<Predicate> mGuards;
  bool mHasOtherwise;
};

class FlowOperation final : public CompositeOperation
{
public:
  ~FlowOperation() override { stop(); }
  FlowOperation(OperationPtr body, std::vector<DataBinding> inputs = {},
                std::vector<DataBinding> outputs = {});
private:
  ChildResult execute(BlackboardPtr blackboard) override;
  std::vector<DataBinding> mInputs;
  std::vector<DataBinding> mOutputs;
};

class RepeatOperation final : public CompositeOperation
{
public:
  ~RepeatOperation() override { stop(); }
  // 0 iterations = forever; minimum interval measured from start to start.
  RepeatOperation(OperationPtr body, unsigned iterations, Clock::duration period);
private:
  ChildResult execute(BlackboardPtr blackboard) override;
  unsigned mIterations;
  Clock::duration mPeriod;
};

class RetryOperation final : public CompositeOperation
{
public:
  ~RetryOperation() override { stop(); }
  // attempts is total attempts, including the first; retry 0 is undefined.
  RetryOperation(OperationPtr body, unsigned attempts);
private:
  ChildResult execute(BlackboardPtr blackboard) override;
  unsigned mAttempts;
};

class WithinOperation final : public CompositeOperation
{
public:
  ~WithinOperation() override { stop(); }
  WithinOperation(OperationPtr primary, OperationPtr fallback, Clock::duration deadline);
private:
  ChildResult execute(BlackboardPtr blackboard) override;
  Clock::duration mDeadline;
};

class OutcomeOperation final : public IOperation
{
public:
  explicit OutcomeOperation(Terminal outcome);
  OperationKind kind() const noexcept override { return OperationKind::Composite; }
  TriggerReply trigger(BlackboardPtr, CompletionCallback) override;
  AbortReply abort() override { return AbortReply::Success; }
  ResetReply reset() override { return ResetReply::Success; }
private:
  Terminal mOutcome;
};

} // namespace koda::yasmin_runtime
