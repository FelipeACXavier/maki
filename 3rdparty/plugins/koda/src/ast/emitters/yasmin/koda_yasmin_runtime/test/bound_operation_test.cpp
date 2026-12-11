#include "koda_yasmin/bound_operation.h"
#include "koda_yasmin/lifecycle_state.h"
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

using namespace koda::yasmin_runtime;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("CHECK failed: " #x); } while (false)

struct Echo final : IOperation {
  OperationKind kind() const noexcept override { return OperationKind::SyncService; }
  TriggerReply trigger(BlackboardPtr bb, CompletionCallback) override {
    bb->set<int>("answer", bb->get<int>("input") + 1);
    return TriggerReply::Done;
  }
  AbortReply abort() override { return AbortReply::Success; }
  ResetReply reset() override { return ResetReply::Success; }
};

struct Deferred final : IOperation {
  CompletionCallback completion;
  std::mutex mutex;
  OperationKind kind() const noexcept override { return OperationKind::AsyncAction; }
  TriggerReply trigger(BlackboardPtr bb, CompletionCallback cb) override {
    std::lock_guard lock(mutex);
    completion = [bb, cb = std::move(cb)](CompletionNotification notice) mutable {
      if (notice.kind == Completion::Success)
        notice.commit = [bb]() { bb->set<int>("answer", 123); };
      cb(std::move(notice));
    };
    return TriggerReply::Accepted;
  }
  AbortReply abort() override {
    CompletionCallback cb;
    { std::lock_guard lock(mutex); cb = completion; }
    if (cb) cb(CompletionNotification{Completion::Aborted});
    return AbortReply::Success;
  }
  ResetReply reset() override { return ResetReply::Success; }
  void completeLate() {
    CompletionCallback cb;
    {std::lock_guard lock(mutex); cb = completion;}
    if (cb) cb(CompletionNotification{Completion::Success});
  }
};

int main() {
  auto bb = std::make_shared<yasmin::Blackboard>();
  bb->set<int>("source", 11);
  {
    auto op = std::make_shared<BoundOperation>(std::make_shared<Echo>(),
        std::vector<DataBinding>{copySlot("source", "input")},
        std::vector<DataBinding>{copySlot("answer", "result")});
    LifecycleState state(op);
    CHECK(state.executeKoda(bb).terminal == Terminal::Next);
    CHECK(bb->get<int>("result") == 12);
    CHECK(!bb->contains("answer"));
  }
  {
    auto inner = std::make_shared<Deferred>();
    auto op = std::make_shared<BoundOperation>(inner,
        std::vector<DataBinding>{copySlot("source", "input")},
        std::vector<DataBinding>{copySlot("answer", "stale_result")});
    LifecycleState state(op);
    auto future = std::async(std::launch::async, [&] { return state.executeKoda(bb); });
    for (int i = 0; i < 1000 && state.phase() != Phase::Running; ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(state.phase() == Phase::Running);
    CHECK(state.abort() == AbortReply::Success);
    CHECK(future.get().terminal == Terminal::Aborted);
    inner->completeLate();
    CHECK(!bb->contains("stale_result"));
  }
  std::cout << "Bound operation data isolation tests passed\n";
}
