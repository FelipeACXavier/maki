#pragma once

#include <string>
#include <yasmin/state.hpp>
#include "koda_yasmin/lifecycle_types.h"

namespace koda::yasmin_runtime
{
class OutcomeState final : public yasmin::State
{
public:
  explicit OutcomeState(std::string outcome)
    : yasmin::State({outcomes::Next, outcomes::Terminated, outcomes::Failure, outcomes::Aborted}),
      mOutcome(std::move(outcome)) {}
  std::string execute(yasmin::Blackboard::SharedPtr) override { return mOutcome; }
private:
  std::string mOutcome;
};
}  // namespace koda::yasmin_runtime
