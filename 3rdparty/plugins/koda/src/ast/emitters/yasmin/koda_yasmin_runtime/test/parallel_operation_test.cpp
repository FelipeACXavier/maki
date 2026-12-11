#include "koda_yasmin/parallel_operation.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <future>
#include <iostream>
#include <mutex>
#include <thread>
using namespace koda::yasmin_runtime;
using namespace std::chrono_literals;
struct Mock final: IOperation {
  TriggerReply start; AbortReply cancel=AbortReply::Success;
  std::atomic<int> starts{0}, aborts{0};
  std::mutex mutex; CompletionCallback cb;
  explicit Mock(TriggerReply s):start(s){}
  OperationKind kind() const noexcept override {return OperationKind::Composite;}
  TriggerReply trigger(yasmin::Blackboard::SharedPtr, CompletionCallback completion) override {
    ++starts; std::lock_guard lock(mutex);cb=std::move(completion);return start;
  }
  AbortReply abort() override {++aborts;return cancel;}
  ResetReply reset() override {return ResetReply::Success;}
  void complete(Completion result) {CompletionCallback tmp; {std::lock_guard lock(mutex);tmp=cb;}tmp(CompletionNotification{result});}
};
static Terminal run(std::shared_ptr<IOperation> op) {return LifecycleState(std::move(op)).executeKoda(std::make_shared<yasmin::Blackboard>()).terminal;}
int main() {
  {
    auto a=std::make_shared<Mock>(TriggerReply::Done);
    auto b=std::make_shared<Mock>(TriggerReply::Done);
    assert(run(std::make_shared<ParallelOperation>(std::vector<std::shared_ptr<IOperation>>{a,b}))==Terminal::Next);
    assert(a->starts==1 && b->starts==1);
  }
  {
    auto fail=std::make_shared<Mock>(TriggerReply::Failure);
    auto active=std::make_shared<Mock>(TriggerReply::Accepted);
    assert(run(std::make_shared<ParallelOperation>(std::vector<std::shared_ptr<IOperation>>{fail,active}))==Terminal::Fail);
    assert(fail->starts==1 && active->starts==1 && active->aborts==1);
  }
  {
    auto term=std::make_shared<Mock>(TriggerReply::Terminate);
    auto active=std::make_shared<Mock>(TriggerReply::Accepted);
    assert(run(std::make_shared<ParallelOperation>(std::vector<std::shared_ptr<IOperation>>{term,active}))==Terminal::Terminate);
    assert(active->aborts==1);
  }
  {
    auto active=std::make_shared<Mock>(TriggerReply::Accepted);
    auto active2=std::make_shared<Mock>(TriggerReply::Accepted);
    auto parent=std::make_shared<LifecycleState>(std::make_shared<ParallelOperation>(std::vector<std::shared_ptr<IOperation>>{active,active2}));
    auto bb=std::make_shared<yasmin::Blackboard>();
    auto future=std::async(std::launch::async,[&]{return parent->executeKoda(bb).terminal;});
    for(int i=0;i<2000 && (active->starts==0 || active2->starts==0);++i)std::this_thread::sleep_for(1ms);
    assert(active->starts==1 && active2->starts==1);
    assert(parent->abort()==AbortReply::Success);
    assert(future.wait_for(2s)==std::future_status::ready);
    assert(future.get()==Terminal::Aborted);
    assert(active->aborts>=1 && active2->aborts>=1);
  }
  std::cout << "parallel operation tests passed\n";
}
