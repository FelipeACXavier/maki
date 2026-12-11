#include "koda_yasmin/lifecycle_state.h"

#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

using namespace koda::yasmin_runtime;
using namespace std::chrono_literals;

// Keep checks active in Release builds (unlike CHECK()).
#define CHECK(condition) \
  do { if (!(condition)) throw std::runtime_error("CHECK failed: " #condition); } while (false)

struct MockOperation final : IOperation
{
  OperationKind operationKind = OperationKind::AsyncAction;
  TriggerReply triggerResult = TriggerReply::Accepted;
  AbortReply abortResult = AbortReply::Success;
  ResetReply resetResult = ResetReply::Success;
  std::optional<CompletionNotification> abortCompletion;
  std::optional<CompletionNotification> immediateCompletion;
  std::mutex mutex;
  CompletionCallback callback;
  int triggerCount = 0;
  int abortCount = 0;
  int resetCount = 0;

  OperationKind kind() const noexcept override { return operationKind; }
  TriggerReply trigger(yasmin::Blackboard::SharedPtr, CompletionCallback completion) override
  {
    {
      std::lock_guard lock(mutex);
      ++triggerCount;
      callback = completion;
    }
    if (immediateCompletion)
      completion(*immediateCompletion);
    return triggerResult;
  }
  AbortReply abort() override
  {
    CompletionCallback current;
    {
      std::lock_guard lock(mutex);
      ++abortCount;
      current = callback;
    }
    if (abortCompletion)
      current(*abortCompletion);
    return abortResult;
  }
  ResetReply reset() override
  {
    std::lock_guard lock(mutex);
    ++resetCount;
    return resetResult;
  }
  CompletionCallback currentCallback()
  {
    std::lock_guard lock(mutex);
    return callback;
  }
  void complete(Completion outcome, std::function<void()> commit = {})
  {
    currentCallback()(CompletionNotification{outcome, std::move(commit)});
  }
};

void waitForPhase(const LifecycleState& state, Phase expected)
{
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (state.phase() != expected)
  {
    if (std::chrono::steady_clock::now() > deadline)
      throw std::runtime_error("Timeout waiting for phase");
    std::this_thread::yield();
  }
}

int main()
{
  auto bb = std::make_shared<yasmin::Blackboard>();

  // Synchronous service DONE and FAILURE, including explicit reset.
  {
    auto op = std::make_shared<MockOperation>();
    op->operationKind = OperationKind::SyncService;
    op->triggerResult = TriggerReply::Done;
    LifecycleState state(op);
    auto result = state.executeKoda(bb);
    CHECK(result.terminal == Terminal::Next);
    CHECK(result.trigger == TriggerReply::Done);
    CHECK(!result.completion);
    CHECK(state.phase() == Phase::Idle);
    op->triggerResult = TriggerReply::Failure;
    result = state.executeKoda(bb);
    CHECK(result.terminal == Terminal::Fail);
    CHECK(state.phase() == Phase::Error);
    CHECK(state.reset() == ResetReply::Success);
    CHECK(state.phase() == Phase::Idle);
    CHECK(op->resetCount == 1);
  }

  // Composite synchronous termination must not become ordinary Next.
  {
    auto op = std::make_shared<MockOperation>();
    op->operationKind = OperationKind::Composite;
    op->triggerResult = TriggerReply::Terminate;
    LifecycleState state(op);
    const auto result = state.executeKoda(bb);
    CHECK(result.terminal == Terminal::Terminate);
    CHECK(!result.completion);
  }

  // Async ACCEPTED followed by SUCCESS commits result data once.
  {
    auto op = std::make_shared<MockOperation>();
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    int writes = 0;
    op->complete(Completion::Success, [&] { ++writes; });
    CHECK(future.get().terminal == Terminal::Next);
    CHECK(writes == 1);
    op->complete(Completion::Success, [&] { ++writes; });
    CHECK(writes == 1);
  }

  // A completion emitted inside trigger() must wait until ACCEPTED is known.
  {
    auto op = std::make_shared<MockOperation>();
    op->immediateCompletion = CompletionNotification{Completion::Success, {}};
    LifecycleState state(op);
    const auto result = state.executeKoda(bb);
    CHECK(result.trigger == TriggerReply::Accepted);
    CHECK(result.terminal == Terminal::Next);
    CHECK(result.completion == Completion::Success);
  }

  // Primitive abort SUCCESS guarantees Idle, without inventing a completion event.
  {
    auto op = std::make_shared<MockOperation>();
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    const auto stale = op->currentCallback();
    CHECK(state.abort() == AbortReply::Success);
    const auto result = future.get();
    CHECK(result.terminal == Terminal::Aborted);
    CHECK(!result.completion);
    CHECK(state.phase() == Phase::Idle);
    stale(CompletionNotification{Completion::Success, {}});
    CHECK(state.phase() == Phase::Idle);
  }

  // Abort failure leaves Error; reset is necessary before reuse.
  {
    auto op = std::make_shared<MockOperation>();
    op->abortResult = AbortReply::Failure;
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    CHECK(state.abort() == AbortReply::Failure);
    CHECK(future.get().terminal == Terminal::Fail);
    CHECK(state.phase() == Phase::Error);
    CHECK(state.reset() == ResetReply::Success);
  }

  // A composite HANDLING reply keeps the YASMIN state active. Later handler
  // success can resume normally; cancel must not become "terminated".
  {
    auto op = std::make_shared<MockOperation>();
    op->operationKind = OperationKind::Composite;
    op->abortResult = AbortReply::Handling;
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    state.cancel_state();
    CHECK(state.lastAbort() == AbortReply::Handling);
    CHECK(state.phase() == Phase::Handling);
    op->complete(Completion::Success);
    const auto result = future.get();
    CHECK(result.terminal == Terminal::Next);
    CHECK(result.completion == Completion::Success);
  }

  // A composite abort reply is not the same as a compositional completion:
  // the synchronous abort handler can choose Next or Terminate.
  for (const auto completed : {Completion::Success, Completion::Terminated})
  {
    auto op = std::make_shared<MockOperation>();
    op->operationKind = OperationKind::Composite;
    op->abortCompletion = CompletionNotification{completed, {}};
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    CHECK(state.abort() == AbortReply::Success);
    const auto result = future.get();
    CHECK(result.terminal == (completed == Completion::Success ? Terminal::Next : Terminal::Terminate));
    CHECK(result.completion == completed);
    CHECK(state.phase() == Phase::Idle);
  }

  // A callback from generation 1 must not complete generation 2 or write data.
  {
    auto op = std::make_shared<MockOperation>();
    LifecycleState state(op);
    auto first = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    auto stale = op->currentCallback();
    CHECK(state.abort() == AbortReply::Success);
    CHECK(first.get().terminal == Terminal::Aborted);

    auto second = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    std::atomic<int> writes = 0;
    stale(CompletionNotification{Completion::Success, [&] { ++writes; }});
    CHECK(state.phase() == Phase::Running);
    CHECK(writes == 0);
    op->complete(Completion::Success, [&] { ++writes; });
    CHECK(second.get().terminal == Terminal::Next);
    CHECK(writes == 1);
    CHECK(state.generation() == 2);
  }

  // An asynchronous failure remains Error until explicitly reset.
  {
    auto op = std::make_shared<MockOperation>();
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    op->complete(Completion::Failure);
    CHECK(future.get().terminal == Terminal::Fail);
    CHECK(state.phase() == Phase::Error);
    CHECK(state.reset() == ResetReply::Success);
    CHECK(state.phase() == Phase::Idle);
  }

  // Results must not be committed on unsuccessful completions, and a commit
  // exception causes a local execution failure without rewriting the event.
  {
    auto op = std::make_shared<MockOperation>();
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    int writes = 0;
    op->complete(Completion::Failure, [&] { ++writes; });
    const auto result = future.get();
    CHECK(result.terminal == Terminal::Fail);
    CHECK(result.completion == Completion::Failure);
    CHECK(writes == 0);
  }
  {
    auto op = std::make_shared<MockOperation>();
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    op->complete(Completion::Success, [] { throw std::runtime_error("bad output"); });
    const auto result = future.get();
    CHECK(result.terminal == Terminal::Fail);
    CHECK(result.completion == Completion::Success);
    CHECK(state.lastError() == "bad output");
  }

  // Enforce the KODA primitive contracts from semantics V3.
  {
    auto op = std::make_shared<MockOperation>();
    op->operationKind = OperationKind::AsyncAction;
    op->triggerResult = TriggerReply::Done; // Forbidden for async actions.
    LifecycleState state(op);
    CHECK(state.executeKoda(bb).terminal == Terminal::Fail);
    CHECK(!state.lastError().empty());
  }
  {
    auto op = std::make_shared<MockOperation>();
    op->operationKind = OperationKind::SyncService;
    op->triggerResult = TriggerReply::Accepted; // Forbidden for services.
    LifecycleState state(op);
    CHECK(state.executeKoda(bb).terminal == Terminal::Fail);
    CHECK(!state.lastError().empty());
  }
  {
    auto op = std::make_shared<MockOperation>();
    op->operationKind = OperationKind::AsyncAction;
    op->abortResult = AbortReply::Handling; // Forbidden for primitive abort.
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    waitForPhase(state, Phase::Running);
    CHECK(state.abort() == AbortReply::Failure);
    CHECK(future.get().terminal == Terminal::Fail);
    CHECK(!state.lastError().empty());
  }

  std::cout << "All KODA/YASMIN lifecycle adapter tests passed\n";
}
