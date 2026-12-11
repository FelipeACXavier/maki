#include "koda_yasmin/handler_operation.h"
#include "koda_yasmin/composite_operations.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <future>
#include <iostream>
#include <mutex>
#include <thread>
using namespace koda::yasmin_runtime;
using namespace std::chrono_literals;
struct Mock: IOperation {
  TriggerReply response;
  std::atomic<int> starts{0}, aborts{0}, resets{0};
  std::mutex mutex; CompletionCallback cb;
  explicit Mock(TriggerReply reply):response(reply){}
  OperationKind kind() const noexcept override {return OperationKind::Composite;}
  TriggerReply trigger(BlackboardPtr, CompletionCallback completion) override {
    ++starts;std::lock_guard lock(mutex);cb=std::move(completion);return response;
  }
  AbortReply abort() override {++aborts;return AbortReply::Success;}
  ResetReply reset() override {++resets;return ResetReply::Success;}
};
static Terminal run(OperationPtr operation) {return LifecycleState(std::move(operation)).executeKoda(std::make_shared<yasmin::Blackboard>()).terminal;}
int main() {
  {
    auto primary=std::make_shared<Mock>(TriggerReply::Done);
    auto handler=std::make_shared<Mock>(TriggerReply::Done);
    assert(run(std::make_shared<HandlerOperation>(primary,handler))==Terminal::Next);
    assert(primary->starts==1 && handler->starts==0);
  }
  {
    auto primary=std::make_shared<Mock>(TriggerReply::Failure);
    auto handler=std::make_shared<Mock>(TriggerReply::Done);
    assert(run(std::make_shared<HandlerOperation>(primary,handler))==Terminal::Fail);
    assert(primary->starts==1 && handler->starts==1);
  }
  {
    auto primary=std::make_shared<Mock>(TriggerReply::Accepted);
    auto handler=std::make_shared<Mock>(TriggerReply::Done);
    auto wrapper=std::make_shared<LifecycleState>(std::make_shared<HandlerOperation>(primary,std::shared_ptr<IOperation>{},handler));
    auto future=std::async(std::launch::async,[&]{return wrapper->executeKoda(std::make_shared<yasmin::Blackboard>()).terminal;});
    for(int i=0;i<2000 && primary->starts==0;++i)std::this_thread::sleep_for(1ms);
    assert(primary->starts==1);
    assert(wrapper->abort()==AbortReply::Handling);
    assert(future.wait_for(2s)==std::future_status::ready);
    assert(future.get()==Terminal::Next);
    assert(handler->starts==1);
  }
  {
    auto primary=std::make_shared<Mock>(TriggerReply::Accepted);
    auto handler=std::make_shared<OutcomeOperation>(Terminal::Terminate);
    auto wrapper=std::make_shared<LifecycleState>(std::make_shared<HandlerOperation>(primary,std::shared_ptr<IOperation>{},handler));
    auto future=std::async(std::launch::async,[&]{return wrapper->executeKoda(std::make_shared<yasmin::Blackboard>()).terminal;});
    for(int i=0;i<2000 && primary->starts==0;++i)std::this_thread::sleep_for(1ms);
    assert(wrapper->abort()==AbortReply::Handling);
    assert(future.wait_for(2s)==std::future_status::ready);
    assert(future.get()==Terminal::Terminate);
  }
  std::cout << "handler operation tests passed\n";
}
