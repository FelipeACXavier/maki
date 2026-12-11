// Integration test: unlike lifecycle_state_test, this uses YASMIN's real
// StateMachine and its operator() to verify transition wiring.
#include "koda_yasmin/lifecycle_state.h"

#include <yasmin/state_machine.hpp>

#include <iostream>
#include <memory>
#include <stdexcept>

using namespace koda::yasmin_runtime;

#define CHECK(condition) \
  do { if (!(condition)) throw std::runtime_error("CHECK failed: " #condition); } while (false)

class ImmediateOperation final : public IOperation
{
public:
  explicit ImmediateOperation(TriggerReply reply) : mReply(reply) {}
  OperationKind kind() const noexcept override { return OperationKind::Composite; }
  TriggerReply trigger(yasmin::Blackboard::SharedPtr, CompletionCallback) override
  {
    ++invocations;
    return mReply;
  }
  AbortReply abort() override { return AbortReply::Success; }
  ResetReply reset() override { return ResetReply::Success; }
  int invocations = 0;

private:
  TriggerReply mReply;
};

int main()
{
  auto first = std::make_shared<ImmediateOperation>(TriggerReply::Done);
  auto second = std::make_shared<ImmediateOperation>(TriggerReply::Terminate);
  auto third = std::make_shared<ImmediateOperation>(TriggerReply::Done);

  auto machine = std::make_shared<yasmin::StateMachine>(
      std::set<std::string>{outcomes::Next, outcomes::Terminated,
                            outcomes::Failure, outcomes::Aborted});
  machine->add_state("FIRST", std::make_shared<LifecycleState>(first),
                     {{outcomes::Next, "SECOND"},
                      {outcomes::Terminated, outcomes::Terminated},
                      {outcomes::Failure, outcomes::Failure},
                      {outcomes::Aborted, outcomes::Aborted}});
  machine->add_state("SECOND", std::make_shared<LifecycleState>(second),
                     {{outcomes::Next, "THIRD"},
                      {outcomes::Terminated, outcomes::Terminated},
                      {outcomes::Failure, outcomes::Failure},
                      {outcomes::Aborted, outcomes::Aborted}});
  machine->add_state("THIRD", std::make_shared<LifecycleState>(third),
                     {{outcomes::Next, outcomes::Next},
                      {outcomes::Terminated, outcomes::Terminated},
                      {outcomes::Failure, outcomes::Failure},
                      {outcomes::Aborted, outcomes::Aborted}});

  const auto result = (*machine)(std::make_shared<yasmin::Blackboard>());
  CHECK(result == outcomes::Terminated);
  CHECK(first->invocations == 1);
  CHECK(second->invocations == 1);
  CHECK(third->invocations == 0);
  std::cout << "YASMIN state machine integration test passed\n";
}
