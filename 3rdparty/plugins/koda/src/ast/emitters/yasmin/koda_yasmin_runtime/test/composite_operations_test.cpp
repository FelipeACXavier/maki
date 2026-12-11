#include "koda_yasmin/composite_operations.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <future>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

using namespace koda::yasmin_runtime;
using namespace std::chrono_literals;

struct MockOperation final : IOperation
{
  explicit MockOperation(std::vector<TriggerReply> responses, bool async = false)
    : replies(std::move(responses)), asynchronous(async) {}
  std::vector<TriggerReply> replies;
  bool asynchronous;
  std::atomic<int> starts{0}, aborts{0}, resets{0};
  std::mutex mutex;
  CompletionCallback callback;
  AbortReply abortResult = AbortReply::Success;
  OperationKind kind() const noexcept override { return asynchronous ? OperationKind::AsyncAction : OperationKind::Composite; }
  TriggerReply trigger(BlackboardPtr, CompletionCallback cb) override
  {
    auto index=starts++;
    { std::lock_guard lock(mutex); callback=std::move(cb); }
    return index < static_cast<int>(replies.size()) ? replies[index] : TriggerReply::Failure;
  }
  AbortReply abort() override { ++aborts; return abortResult; }
  ResetReply reset() override { ++resets; return ResetReply::Success; }
  void complete(Completion result)
  {
    CompletionCallback cb;
    { std::lock_guard lock(mutex); cb=callback; }
    cb(CompletionNotification{result});
  }
};

static Terminal run(OperationPtr operation, const BlackboardPtr& bb)
{
  return LifecycleState(std::move(operation)).executeKoda(bb).terminal;
}

int main()
{
  auto bb=std::make_shared<yasmin::Blackboard>();
  {
    auto inner=std::make_shared<MockOperation>(std::vector{TriggerReply::Done,TriggerReply::Done,TriggerReply::Done,TriggerReply::Done});
    auto outer=std::make_shared<MockOperation>(std::vector{TriggerReply::Done,TriggerReply::Done});
    auto nested=std::make_shared<RepeatOperation>(std::make_shared<RepeatOperation>(inner, 2, 0ms), 2, 0ms);
    assert(run(std::make_shared<SequenceOperation>(std::vector<OperationPtr>{nested, outer}),bb)==Terminal::Next);
    assert(inner->starts==4 && outer->starts==1);
  }
  {
    auto fail=std::make_shared<MockOperation>(std::vector{TriggerReply::Failure,TriggerReply::Done});
    auto nested=std::make_shared<RetryOperation>(
      std::make_shared<SequenceOperation>(std::vector<OperationPtr>{fail, std::make_shared<OutcomeOperation>(Terminal::Next)}),2);
    assert(run(nested,bb)==Terminal::Next);
    assert(fail->starts==2 && fail->resets==1);
  }
  {
    auto first=std::make_shared<MockOperation>(std::vector{TriggerReply::Done});
    auto unreachable=std::make_shared<MockOperation>(std::vector{TriggerReply::Done});
    auto choice=std::make_shared<ChoiceOperation>(std::vector<OperationChoiceBranch>{
      {[](const BlackboardPtr&){return false;}, unreachable},
      {[](const BlackboardPtr&){return true;}, first}});
    assert(run(std::make_shared<RepeatOperation>(choice,1,0ms),bb)==Terminal::Next);
    assert(first->starts==1 && unreachable->starts==0);
  }
  {
    auto nested=std::make_shared<SequenceOperation>(std::vector<OperationPtr>{
      std::make_shared<OutcomeOperation>(Terminal::Terminate),
      std::make_shared<OutcomeOperation>(Terminal::Fail)});
    assert(run(std::make_shared<RetryOperation>(nested,3),bb)==Terminal::Terminate);
  }
  {
    bb->set<int>("arg",7);
    auto flowBody=std::make_shared<MockOperation>(std::vector{TriggerReply::Done});
    auto flow=std::make_shared<FlowOperation>(flowBody,
      std::vector<DataBinding>{inputValue<int>("flow_arg", [](const BlackboardPtr& b){return b->get<int>("arg");})});
    assert(run(std::make_shared<RepeatOperation>(flow,1,0ms),bb)==Terminal::Next);
    assert(!bb->contains("flow_arg"));
  }
  {
    auto primary=std::make_shared<MockOperation>(std::vector{TriggerReply::Accepted},true);
    auto unreachable=std::make_shared<MockOperation>(std::vector{TriggerReply::Done});
    auto fallback=std::make_shared<MockOperation>(std::vector{TriggerReply::Done});
    auto within=std::make_shared<WithinOperation>(
      std::make_shared<SequenceOperation>(std::vector<OperationPtr>{primary,unreachable}),fallback,20ms);
    assert(run(within,bb)==Terminal::Next);
    assert(primary->aborts==1 && unreachable->starts==0 && fallback->starts==1);
  }
  {
    auto blocked=std::make_shared<MockOperation>(std::vector{TriggerReply::Accepted},true);
    auto skipped=std::make_shared<MockOperation>(std::vector{TriggerReply::Done});
    auto repeat=std::make_shared<RepeatOperation>(
      std::make_shared<SequenceOperation>(std::vector<OperationPtr>{blocked,skipped}),0,0ms);
    auto adapter=std::make_shared<LifecycleState>(repeat);
    auto result=std::async(std::launch::async,[&]{return adapter->executeKoda(bb).terminal;});
    for(int i=0;i<10000 && !blocked->starts;++i)std::this_thread::sleep_for(100us);
    assert(blocked->starts==1);
    assert(adapter->abort()==AbortReply::Success);
    assert(result.get()==Terminal::Aborted);
    assert(skipped->starts==0);
  }
  {
    // Composite abort reply HANDLING is not treated as an Idle operation.
    auto held=std::make_shared<MockOperation>(std::vector{TriggerReply::Accepted},true);
    held->asynchronous=false; // HANDLING is reserved for composites, not primitive capabilities.
    held->abortResult=AbortReply::Handling;
    auto adapter=std::make_shared<LifecycleState>(std::make_shared<RepeatOperation>(held, 0, 0ms));
    auto outcome=std::async(std::launch::async,[&]{return adapter->executeKoda(bb).terminal;});
    for(int i=0;i<10000 && !held->starts;++i)std::this_thread::sleep_for(100us);
    assert(held->starts==1);
    assert(adapter->abort()==AbortReply::Handling);
    assert(adapter->phase()==Phase::Handling);
    held->complete(Completion::Aborted);
    assert(outcome.get()==Terminal::Aborted);
  }
  {
    // A failed timeout cancellation must suppress fallback execution.
    auto held=std::make_shared<MockOperation>(std::vector{TriggerReply::Accepted},true);
    held->abortResult=AbortReply::Failure;
    auto fallback=std::make_shared<MockOperation>(std::vector{TriggerReply::Done});
    auto within=std::make_shared<WithinOperation>(held, fallback, 10ms);
    assert(run(within,bb)==Terminal::Fail);
    assert(fallback->starts==0);
  }
  std::cout << "compositional runtime tests passed\n";
}
