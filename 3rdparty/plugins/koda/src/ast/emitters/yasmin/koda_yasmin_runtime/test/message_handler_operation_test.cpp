#include "koda_yasmin/message_handler_operation.h"
#include "koda_yasmin/bound_operation.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <future>
#include <iostream>
#include <mutex>
#include <thread>
using namespace koda::yasmin_runtime;
using namespace std::chrono_literals;

struct MockOperation final : IOperation {
  TriggerReply response;
  std::atomic<int> starts{0}, aborts{0}, resets{0};
  std::mutex mutex;
  CompletionCallback completion;
  std::function<void()> onTrigger;
  explicit MockOperation(TriggerReply reply):response(reply){}
  OperationKind kind() const noexcept override {return OperationKind::Composite;}
  TriggerReply trigger(BlackboardPtr, CompletionCallback callback) override {
    ++starts;
    {std::lock_guard lock(mutex); completion=std::move(callback);}
    if (onTrigger) onTrigger();
    return response;
  }
  AbortReply abort() override {++aborts;return AbortReply::Success;}
  ResetReply reset() override {++resets;return ResetReply::Success;}
  void signal(Completion outcome) {
    CompletionCallback callback;
    {std::lock_guard lock(mutex); callback=completion;}
    assert(callback);
    callback(CompletionNotification{outcome});
  }
};

static void until(std::function<bool()> predicate) {
  for(int n=0;n<1500 && !predicate();++n) std::this_thread::sleep_for(1ms);
  assert(predicate());
}
static Terminal run(std::shared_ptr<IOperation> operation, const BlackboardPtr& bb) {
  return LifecycleState(std::move(operation)).executeKoda(bb).terminal;
}

int main() {
  const EventKey key{11, 42};
  auto bus=std::make_shared<MessageEventBus>();
  {
    std::atomic<int> seen{0};
    auto sub=bus->subscribe(key, [&](const MessageEvent&){++seen;});
    bus->publish({{12,42}});
    bus->publish({{11,43}});
    assert(seen==0);
    bus->publish({key});
    assert(seen==1);
    sub.reset();
    bus->publish({key});
    assert(seen==1);
  }
  // Interrupting: primary is aborted, then handler runs, no later signal accepted.
  {
    auto primary=std::make_shared<MockOperation>(TriggerReply::Accepted);
    auto handler=std::make_shared<MockOperation>(TriggerReply::Done);
    auto wrapped=std::make_shared<MessageHandlerOperation>(primary,handler,bus,key,MessageMode::Interrupting);
    auto future=std::async(std::launch::async,[&]{return run(wrapped,std::make_shared<yasmin::Blackboard>());});
    until([&]{return primary->starts==1;});
    bus->publish({key});
    assert(future.wait_for(2s)==std::future_status::ready);
    assert(future.get()==Terminal::Next);
    assert(primary->aborts==1 && handler->starts==1);
  }
  // Non-interrupting: event starts handler while primary continues. Duplicates
  // during the handler are ignored. Primary must wait for active handler.
  {
    auto primary=std::make_shared<MockOperation>(TriggerReply::Accepted);
    auto handler=std::make_shared<MockOperation>(TriggerReply::Accepted);
    auto wrapped=std::make_shared<MessageHandlerOperation>(primary,handler,bus,key,MessageMode::ContinuePrimary);
    auto future=std::async(std::launch::async,[&]{return run(wrapped,std::make_shared<yasmin::Blackboard>());});
    until([&]{return primary->starts==1;});
    bus->publish({key});
    until([&]{return handler->starts==1;});
    bus->publish({key});
    primary->signal(Completion::Success);
    assert(future.wait_for(40ms)==std::future_status::timeout);
    handler->signal(Completion::Success);
    assert(future.wait_for(2s)==std::future_status::ready);
    assert(future.get()==Terminal::Next);
    assert(primary->aborts==0 && handler->starts==1);
  }
  // A second message *after* the first handler has completed may start
  // another handler while the primary is still executing.
  {
    auto primary=std::make_shared<MockOperation>(TriggerReply::Accepted);
    auto handler=std::make_shared<MockOperation>(TriggerReply::Done);
    auto wrapped=std::make_shared<MessageHandlerOperation>(primary,handler,bus,key,MessageMode::ContinuePrimary);
    auto future=std::async(std::launch::async,[&]{return run(wrapped,std::make_shared<yasmin::Blackboard>());});
    until([&]{return primary->starts==1;});
    bus->publish({key});
    until([&]{return handler->starts==1;});
    std::this_thread::sleep_for(20ms); // let the coordinator consume completion
    bus->publish({key});
    until([&]{return handler->starts==2;});
    primary->signal(Completion::Success);
    assert(future.wait_for(2s)==std::future_status::ready);
    assert(future.get()==Terminal::Next);
  }
  // A signal emitted during trigger() is visible because the subscription
  // is installed before starting the primary operation.
  {
    auto primary=std::make_shared<MockOperation>(TriggerReply::Accepted);
    auto handler=std::make_shared<MockOperation>(TriggerReply::Done);
    primary->onTrigger=[bus,key]{bus->publish({key});};
    auto wrapped=std::make_shared<MessageHandlerOperation>(primary,handler,bus,key,MessageMode::Interrupting);
    assert(run(wrapped,std::make_shared<yasmin::Blackboard>())==Terminal::Next);
    assert(primary->aborts==1 && handler->starts==1);
  }
  // Non-interrupting handler failure stops primary; failure propagates.
  {
    auto primary=std::make_shared<MockOperation>(TriggerReply::Accepted);
    auto handler=std::make_shared<MockOperation>(TriggerReply::Failure);
    auto wrapped=std::make_shared<MessageHandlerOperation>(primary,handler,bus,key,MessageMode::ContinuePrimary);
    auto future=std::async(std::launch::async,[&]{return run(wrapped,std::make_shared<yasmin::Blackboard>());});
    until([&]{return primary->starts==1;});
    bus->publish({key});
    assert(future.wait_for(2s)==std::future_status::ready);
    assert(future.get()==Terminal::Fail);
    assert(primary->aborts==1);
  }
  // Event payload is copied by explicit bindings, into handler local BB.
  {
    struct Inspect final: IOperation {
      std::atomic<int> value{-1};
      OperationKind kind() const noexcept override {return OperationKind::Composite;}
      TriggerReply trigger(BlackboardPtr bb, CompletionCallback) override { value=bb->get<int>("event_9"); return TriggerReply::Done; }
      AbortReply abort() override {return AbortReply::Success;}
      ResetReply reset() override {return ResetReply::Success;}
    };
    auto primary=std::make_shared<MockOperation>(TriggerReply::Accepted);
    auto handler=std::make_shared<Inspect>();
    auto wrapped=std::make_shared<MessageHandlerOperation>(primary,handler,bus,key,MessageMode::Interrupting,
      std::vector<DataBinding>{copySlot("value","event_9")});
    auto future=std::async(std::launch::async,[&]{return run(wrapped,std::make_shared<yasmin::Blackboard>());});
    until([&]{return primary->starts==1;});
    auto data=std::make_shared<yasmin::Blackboard>(); data->set<int>("value",123);
    bus->publish({key,data});
    assert(future.wait_for(2s)==std::future_status::ready);
    assert(future.get()==Terminal::Next && handler->value==123);
  }
  // Aborting a running wrapper returns HANDLING, and no handler may continue.
  {
    auto primary=std::make_shared<MockOperation>(TriggerReply::Accepted);
    auto handler=std::make_shared<MockOperation>(TriggerReply::Done);
    auto wrapped=std::make_shared<MessageHandlerOperation>(primary,handler,bus,key,MessageMode::ContinuePrimary);
    auto state=std::make_shared<LifecycleState>(wrapped);
    auto future=std::async(std::launch::async,[&]{return state->executeKoda(std::make_shared<yasmin::Blackboard>()).terminal;});
    until([&]{return primary->starts==1;});
    assert(state->abort()==AbortReply::Handling);
    assert(future.wait_for(2s)==std::future_status::ready);
    assert(future.get()==Terminal::Aborted);
  }
  std::cout << "message handler tests passed\n";
}
