#include "koda_yasmin/sequence_operation.h"
#include "koda_yasmin/control_states.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <future>
#include <thread>
#include <vector>

using namespace koda::yasmin_runtime;
using namespace std::chrono_literals;

struct TestOp final : IOperation {
  explicit TestOp(std::vector<TriggerReply> replies, bool async=false) : replies(std::move(replies)), async(async) {}
  std::vector<TriggerReply> replies;
  bool async = false;
  std::atomic<int> starts=0;
  std::atomic<int> resets=0;
  std::atomic<int> aborts=0;
  CompletionCallback cb;
  OperationKind kind() const noexcept override { return async ? OperationKind::AsyncAction : OperationKind::Composite; }
  TriggerReply trigger(yasmin::Blackboard::SharedPtr, CompletionCallback completion) override {
    const auto i=starts++;
    cb=std::move(completion);
    if (i>=static_cast<int>(replies.size())) return TriggerReply::Failure;
    return replies[i];
  }
  AbortReply abort() override { ++aborts; return AbortReply::Success; }
  ResetReply reset() override { ++resets; return ResetReply::Success; }
};

int main() {
  auto bb=std::make_shared<yasmin::Blackboard>();
  {
    auto first=std::make_shared<TestOp>(std::vector{TriggerReply::Done, TriggerReply::Done});
    auto second=std::make_shared<TestOp>(std::vector{TriggerReply::Done, TriggerReply::Done});
    auto composed=makeLifecycleSequence({std::make_shared<LifecycleState>(first), std::make_shared<LifecycleState>(second)});
    RepeatState repeat(composed, 2, 0ms);
    assert(repeat.execute(bb)==outcomes::Next);
    assert(first->starts==2 && second->starts==2);
  }
  {
    auto first=std::make_shared<TestOp>(std::vector{TriggerReply::Failure, TriggerReply::Done});
    auto second=std::make_shared<TestOp>(std::vector{TriggerReply::Done});
    auto composed=makeLifecycleSequence({std::make_shared<LifecycleState>(first), std::make_shared<LifecycleState>(second)});
    RetryState retry(composed, 2);
    assert(retry.execute(bb)==outcomes::Next);
    assert(first->starts==2 && second->starts==1 && first->resets==1);
  }
  {
    auto first=std::make_shared<TestOp>(std::vector{TriggerReply::Done});
    auto second=std::make_shared<TestOp>(std::vector{TriggerReply::Terminate});
    auto third=std::make_shared<TestOp>(std::vector{TriggerReply::Done});
    auto composed=makeLifecycleSequence({std::make_shared<LifecycleState>(first), std::make_shared<LifecycleState>(second), std::make_shared<LifecycleState>(third)});
    RepeatState repeat(composed, 3, 0ms);
    assert(repeat.execute(bb)==outcomes::Terminated);
    assert(first->starts==1 && second->starts==1 && third->starts==0);
  }
  {
    auto first=std::make_shared<TestOp>(std::vector{TriggerReply::Accepted}, true);
    auto second=std::make_shared<TestOp>(std::vector{TriggerReply::Done});
    auto fallback=std::make_shared<TestOp>(std::vector{TriggerReply::Done});
    auto composed=makeLifecycleSequence({std::make_shared<LifecycleState>(first), std::make_shared<LifecycleState>(second)});
    WithinState within(composed, std::make_shared<LifecycleState>(fallback), 10ms);
    assert(within.execute(bb)==outcomes::Next);
    assert(first->aborts==1 && second->starts==0 && fallback->starts==1);
  }
  {
    auto first=std::make_shared<TestOp>(std::vector{TriggerReply::Accepted}, true);
    auto second=std::make_shared<TestOp>(std::vector{TriggerReply::Done});
    auto composed=makeLifecycleSequence({std::make_shared<LifecycleState>(first), std::make_shared<LifecycleState>(second)});
    RepeatState repeat(composed, 0, 0ms);
    auto result=std::async(std::launch::async, [&]{return repeat.execute(bb);});
    for (int i=0; first->starts==0 && i<10000; ++i) std::this_thread::sleep_for(100us);
    assert(first->starts == 1);
    assert(repeat.abort() == AbortReply::Success);
    assert(result.get()==outcomes::Aborted);
    assert(second->starts==0);
  }
}
