#include "koda_yasmin/flow_builders.h"

#include <stdexcept>
#include <utility>

namespace koda::yasmin_runtime
{
namespace
{
yasmin::Outcomes outcomesSet()
{
  return {outcomes::Next, outcomes::Failure, outcomes::Terminated, outcomes::Aborted};
}

yasmin::Transitions terminalTransitions(const std::string& onNext)
{
  return {{outcomes::Next, onNext}, {outcomes::Failure, outcomes::Failure},
          {outcomes::Terminated, outcomes::Terminated}, {outcomes::Aborted, outcomes::Aborted}};
}
} // namespace

std::shared_ptr<yasmin::StateMachine> makeSequence(const std::string& name, std::vector<StatePtr> steps)
{
  if (name.empty()) throw std::invalid_argument("Sequence name cannot be empty");
  auto graph = std::make_shared<yasmin::StateMachine>(name, outcomesSet());
  if (steps.empty())
  {
    // Use a no-op state rather than constructing an unexecutable empty graph.
    class Empty final : public yasmin::State
    {
    public:
      Empty() : yasmin::State({outcomes::Next}) {}
      std::string execute(BlackboardPtr) override { return outcomes::Next; }
    };
    graph->add_state("STEP_0", std::make_shared<Empty>(), {{outcomes::Next, outcomes::Next}});
    graph->set_start_state("STEP_0");
    return graph;
  }
  for (std::size_t i = 0; i < steps.size(); ++i)
  {
    if (!steps[i]) throw std::invalid_argument("Sequence cannot contain null states");
    const auto id = "STEP_" + std::to_string(i);
    const auto next = i + 1 == steps.size() ? std::string(outcomes::Next) : "STEP_" + std::to_string(i + 1);
    graph->add_state(id, std::move(steps[i]), terminalTransitions(next));
  }
  graph->set_start_state("STEP_0");
  return graph;
}

std::shared_ptr<yasmin::StateMachine> makeChoice(const std::string& name, std::vector<ChoiceBranch> branches,
                                                 StatePtr otherwise)
{
  if (name.empty()) throw std::invalid_argument("Choice name cannot be empty");
  auto graph = std::make_shared<yasmin::StateMachine>(name, outcomesSet());
  std::vector<ChoiceState::When> guards;
  yasmin::Transitions selectTransitions = {{outcomes::Next, outcomes::Next}, {outcomes::Failure, outcomes::Failure}};
  for (std::size_t i = 0; i < branches.size(); ++i)
  {
    if (!branches[i].guard || !branches[i].body)
      throw std::invalid_argument("Choice branch must have guard and body");
    const auto label = "CASE_" + std::to_string(i);
    guards.push_back({label, std::move(branches[i].guard)});
    selectTransitions[label] = label;
    graph->add_state(label, std::move(branches[i].body), terminalTransitions(outcomes::Next));
  }
  std::optional<std::string> otherwiseLabel;
  if (otherwise)
  {
    otherwiseLabel = "OTHERWISE";
    selectTransitions[*otherwiseLabel] = *otherwiseLabel;
    graph->add_state(*otherwiseLabel, std::move(otherwise), terminalTransitions(outcomes::Next));
  }
  graph->add_state("SELECT", std::make_shared<ChoiceState>(std::move(guards), otherwiseLabel), selectTransitions);
  graph->set_start_state("SELECT");
  return graph;
}
} // namespace koda::yasmin_runtime
