#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <yasmin/state.hpp>

#include "koda_yasmin/lifecycle_state.h"

namespace koda::yasmin_runtime
{
using BlackboardPtr = yasmin::Blackboard::SharedPtr;
using Predicate = std::function<bool(const BlackboardPtr&)>;
using DataBinding = std::function<void(const BlackboardPtr&, const BlackboardPtr&)>;

// Guards are evaluated once, in declaration order. The first true guard wins.
// A missing otherwise branch is an ordinary KODA Next (no branch executed).
// The generated YASMIN StateMachine connects each branch outcome to its body.
class ChoiceState final : public yasmin::State
{
public:
  struct When
  {
    std::string outcome;
    Predicate condition;
  };

  explicit ChoiceState(std::vector<When> when, std::optional<std::string> otherwise = std::nullopt);
  std::string execute(BlackboardPtr blackboard) override;

private:
  std::vector<When> mWhen;
  std::optional<std::string> mOtherwise;
};

// A named flow call owns an isolated child blackboard. Generated typed bindings
// move input arguments into it and successful result slots back to the caller.
// Its implementation is a nested YASMIN state graph, not a capability action.
// It must only be instantiated once per simultaneously active call site.
class FlowCallState final : public yasmin::State
{
public:
  FlowCallState(std::shared_ptr<yasmin::State> flow, std::vector<DataBinding> inputs = {},
                std::vector<DataBinding> outputs = {});
  std::string execute(BlackboardPtr blackboard) override;
  void cancel_state() override;

private:
  std::shared_ptr<yasmin::State> mFlow;
  std::vector<DataBinding> mInputs;
  std::vector<DataBinding> mOutputs;
};

// State-level loop operators. They run through LifecycleState to retain the
// child KODA trigger/completion and reset distinctions; generated state graphs
// should not implement retry by wiring a failure edge directly to the child.
// They do not themselves expose a KODA trigger reply: a future generated
// composite IOperation is required for end-to-end macrostep conformance.
class RetryState final : public yasmin::State
{
public:
  RetryState(std::shared_ptr<LifecycleState> body, unsigned attempts);
  std::string execute(BlackboardPtr blackboard) override;
  AbortReply abort();
  void cancel_state() override;
  ResetReply reset();

private:
  std::shared_ptr<LifecycleState> mBody;
  const unsigned mAttempts;
  mutable std::mutex mMutex;
  std::condition_variable mChanged;
  bool mRunning = false;
  bool mExecutingChild = false;
  bool mCancel = false;
};

class RepeatState final : public yasmin::State
{
public:
  // iterations == 0 means unbounded. Period is minimum start-to-start time.
  RepeatState(std::shared_ptr<LifecycleState> body, unsigned iterations,
              std::chrono::steady_clock::duration period);
  std::string execute(BlackboardPtr blackboard) override;
  AbortReply abort();
  void cancel_state() override;
  ResetReply reset();

private:
  std::shared_ptr<LifecycleState> mBody;
  const unsigned mIterations;
  const std::chrono::steady_clock::duration mPeriod;
  mutable std::mutex mMutex;
  std::condition_variable mChanged;
  bool mRunning = false;
  bool mExecutingChild = false;
  bool mCancel = false;
};

// Timing is based on steady_clock occurrence time (not callback dequeue time).
// On timeout, abort the primary and wait for cleanup before triggering fallback.
// It never starts fallback if primary abort fails. This is best-effort timing,
// not a hard real-time guarantee.
class WithinState final : public yasmin::State
{
public:
  WithinState(std::shared_ptr<LifecycleState> primary, std::shared_ptr<LifecycleState> fallback,
              std::chrono::steady_clock::duration deadline);
  std::string execute(BlackboardPtr blackboard) override;
  AbortReply abort();
  void cancel_state() override;
  ResetReply reset();

private:
  std::shared_ptr<LifecycleState> mPrimary;
  std::shared_ptr<LifecycleState> mFallback;
  const std::chrono::steady_clock::duration mDeadline;
  mutable std::mutex mMutex;
  std::condition_variable mChanged;
  bool mRunning = false;
  bool mInFallback = false;
  bool mCancel = false;
};

// Typed binding helpers for generated KODA calls. The type T is generated from
// the resolved IR type; ROS message/record types remain strongly typed.
template <class T>
DataBinding inputValue(const std::string& childKey, std::function<T(const BlackboardPtr&)> expression)
{
  return [childKey, expression = std::move(expression)](const BlackboardPtr& parent, const BlackboardPtr& child) {
    child->set<T>(childKey, expression(parent));
  };
}

template <class T>
DataBinding outputValue(const std::string& childKey, const std::string& parentKey)
{
  return [childKey, parentKey](const BlackboardPtr& child, const BlackboardPtr& parent) {
    parent->set<T>(parentKey, child->get<T>(childKey));
  };
}

} // namespace koda::yasmin_runtime
