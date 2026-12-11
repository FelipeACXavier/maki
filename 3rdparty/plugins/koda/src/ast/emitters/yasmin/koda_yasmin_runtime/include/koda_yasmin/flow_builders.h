#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <yasmin/state_machine.hpp>

#include "koda_yasmin/control_states.h"

namespace koda::yasmin_runtime
{
using StatePtr = std::shared_ptr<yasmin::State>;

// Build native YASMIN machines from generated KODA control-flow nodes.
// Terminate and failure are not treated as ordinary Next transitions.
// The builder never shares an executing child state between concurrent calls.
std::shared_ptr<yasmin::StateMachine> makeSequence(const std::string& name, std::vector<StatePtr> steps);

struct ChoiceBranch
{
  Predicate guard;
  StatePtr body;
};

// First matching guard is selected; an absent otherwise returns Next.
std::shared_ptr<yasmin::StateMachine> makeChoice(const std::string& name, std::vector<ChoiceBranch> branches,
                                                 StatePtr otherwise = {});
} // namespace koda::yasmin_runtime
