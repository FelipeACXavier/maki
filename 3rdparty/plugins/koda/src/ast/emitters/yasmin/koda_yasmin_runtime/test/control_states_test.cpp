#include "koda_yasmin/control_states.h"
#include "koda_yasmin/flow_builders.h"

#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

using namespace koda::yasmin_runtime;
using namespace std::chrono_literals;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("CHECK failed: " #x); } while (false)

struct ScriptOperation final : IOperation
{
  struct Reply { TriggerReply immediate; std::chrono::milliseconds delay{0}; Completion async{Completion::Success}; };
  std::vector<Reply> script;
  std::mutex mutex;
  std::vector<std::thread> threads;
  std::atomic<int> triggers{0};
  std::atomic<int> resets{0};
  std::atomic<int> aborts{0};
  std::vector<std::chrono::steady_clock::time_point> starts;
  AbortReply abortReply = AbortReply::Success;
  CompletionCallback current;
  OperationKind kind() const noexcept override { return OperationKind::Composite; }
  ~ScriptOperation() override
  {
    for (auto& t : threads) if (t.joinable()) t.join();
  }
  TriggerReply trigger(BlackboardPtr, CompletionCallback cb) override
  {
    Reply step;
    {
      std::lock_guard lock(mutex);
      const auto i = triggers++;
      if (i >= static_cast<int>(script.size())) throw std::runtime_error("script exhausted");
      step = script[static_cast<std::size_t>(i)];
      starts.push_back(std::chrono::steady_clock::now());
      current = cb;
      if (step.immediate == TriggerReply::Accepted)
        threads.emplace_back([cb, step] {
          std::this_thread::sleep_for(step.delay);
          cb(CompletionNotification{step.async, {}});
        });
    }
    return step.immediate;
  }
  AbortReply abort() override
  {
    ++aborts;
    if (abortReply == AbortReply::Success)
    {
      CompletionCallback cb;
      { std::lock_guard lock(mutex); cb = current; }
      if (cb) cb(CompletionNotification{Completion::Aborted, {}});
    }
    return abortReply;
  }
  ResetReply reset() override { ++resets; return ResetReply::Success; }
};

struct TimesTwo final : yasmin::State
{
  TimesTwo() : yasmin::State({outcomes::Next}) {}
  std::string execute(BlackboardPtr bb) override
  {
    bb->set<int>("result", bb->get<int>("value") * 2);
    return outcomes::Next;
  }
};

int main()
{
  auto bb = std::make_shared<yasmin::Blackboard>();
  bb->set<int>("x", 7);
  {
    ChoiceState choice({{"first", [](const BlackboardPtr& b) {return b->get<int>("x") > 0;}},
                        {"second", [](const BlackboardPtr&) {return true;}}});
    CHECK(choice.execute(bb) == "first");
    ChoiceState empty({{"a", [](const BlackboardPtr&) { return false; }}});
    CHECK(empty.execute(bb) == outcomes::Next);
    ChoiceState fallback({{"a", [](const BlackboardPtr&) { return false; }}}, "default");
    CHECK(fallback.execute(bb) == "default");
  }
  {
    auto nested = makeSequence("NESTED", {std::make_shared<TimesTwo>()});
    FlowCallState flow(nested,
      {inputValue<int>("value", [](const BlackboardPtr& p) {return p->get<int>("x");})},
      {outputValue<int>("result", "y")});
    CHECK(flow.execute(bb) == outcomes::Next);
    CHECK(bb->get<int>("y") == 14);
    CHECK(!bb->contains("value")); // local data must not leak into parent
  }
  {
    auto choice = makeChoice("CHOOSE", {
      {[](const BlackboardPtr& b) {return b->get<int>("x") > 2;}, std::make_shared<TimesTwo>()}
    });
    auto bb2 = std::make_shared<yasmin::Blackboard>();
    bb2->set<int>("value", 6);
    bb2->set<int>("x", 7);
    CHECK((*choice)(bb2) == outcomes::Next);
    CHECK(bb2->get<int>("result") == 12);
  }
  {
    auto first = std::make_shared<ScriptOperation>();
    auto terminate = std::make_shared<ScriptOperation>();
    auto unreachable = std::make_shared<ScriptOperation>();
    first->script = {{TriggerReply::Done}};
    terminate->script = {{TriggerReply::Terminate}};
    unreachable->script = {{TriggerReply::Done}};
    auto sequence = makeSequence("SEQUENCE", {
      std::make_shared<LifecycleState>(first),
      std::make_shared<LifecycleState>(terminate),
      std::make_shared<LifecycleState>(unreachable)
    });
    CHECK((*sequence)(bb) == outcomes::Terminated);
    CHECK(first->triggers == 1);
    CHECK(terminate->triggers == 1);
    CHECK(unreachable->triggers == 0);
    CHECK((*makeSequence("EMPTY", {}))(bb) == outcomes::Next);
  }
  {
    auto op = std::make_shared<ScriptOperation>();
    op->script = {{TriggerReply::Failure}, {TriggerReply::Failure}, {TriggerReply::Done}};
    RetryState retry(std::make_shared<LifecycleState>(op), 3);
    CHECK(retry.execute(bb) == outcomes::Next);
    CHECK(op->triggers == 3);
    CHECK(op->resets == 2);
  }
  {
    auto op = std::make_shared<ScriptOperation>();
    op->script = {{TriggerReply::Terminate}};
    RetryState retry(std::make_shared<LifecycleState>(op), 3);
    CHECK(retry.execute(bb) == outcomes::Terminated);
    CHECK(op->triggers == 1);
  }
  {
    auto op = std::make_shared<ScriptOperation>();
    op->script = {{TriggerReply::Done}, {TriggerReply::Done}, {TriggerReply::Done}};
    RepeatState repeat(std::make_shared<LifecycleState>(op), 3, 17ms);
    CHECK(repeat.execute(bb) == outcomes::Next);
    CHECK(op->triggers == 3);
    CHECK(op->starts[1] - op->starts[0] >= 16ms);
    CHECK(op->starts[2] - op->starts[1] >= 16ms);
  }
  {
    auto op = std::make_shared<ScriptOperation>();
    op->script = {{TriggerReply::Done}};
    RepeatState repeat(std::make_shared<LifecycleState>(op), 0, 100ms);
    auto future = std::async(std::launch::async, [&] {return repeat.execute(bb);});
    while (op->triggers == 0) std::this_thread::yield();
    CHECK(repeat.abort() == AbortReply::Success);
    CHECK(future.get() == outcomes::Aborted);
  }
  {
    auto op = std::make_shared<ScriptOperation>();
    auto fallback = std::make_shared<ScriptOperation>();
    op->script = {{TriggerReply::Accepted, 120ms, Completion::Success}};
    fallback->script = {{TriggerReply::Done}};
    WithinState within(std::make_shared<LifecycleState>(op), std::make_shared<LifecycleState>(fallback), 20ms);
    CHECK(within.execute(bb) == outcomes::Next);
    CHECK(op->aborts == 1);
    CHECK(fallback->triggers == 1);
  }
  {
    auto op = std::make_shared<ScriptOperation>();
    auto fallback = std::make_shared<ScriptOperation>();
    op->script = {{TriggerReply::Accepted, 5ms, Completion::Success}};
    fallback->script = {{TriggerReply::Done}};
    WithinState within(std::make_shared<LifecycleState>(op), std::make_shared<LifecycleState>(fallback), 100ms);
    CHECK(within.execute(bb) == outcomes::Next);
    CHECK(fallback->triggers == 0);
  }
  {
    auto op = std::make_shared<ScriptOperation>();
    auto fallback = std::make_shared<ScriptOperation>();
    op->script = {{TriggerReply::Accepted, 60ms, Completion::Success}};
    op->abortReply = AbortReply::Failure;
    fallback->script = {{TriggerReply::Done}};
    WithinState within(std::make_shared<LifecycleState>(op), std::make_shared<LifecycleState>(fallback), 10ms);
    CHECK(within.execute(bb) == outcomes::Failure);
    CHECK(fallback->triggers == 0);
  }
  std::cout << "Iteration 2 control-state tests passed\n";
}
