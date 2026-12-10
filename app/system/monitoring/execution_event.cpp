#include "execution_event.h"

namespace maki
{

std::string_view toString(ExecutionState state)
{
  switch (state)
  {
    case ExecutionState::Started:
      return "started";

    case ExecutionState::Succeeded:
      return "succeeded";

    case ExecutionState::Failed:
      return "failed";

    case ExecutionState::Aborted:
      return "aborted";
  }

  return "unknown";
}

std::optional<ExecutionState> executionStateFromString(std::string_view state)
{
  if (state == "started")
    return ExecutionState::Started;

  if (state == "succeeded")
    return ExecutionState::Succeeded;

  if (state == "failed")
    return ExecutionState::Failed;

  if (state == "aborted")
    return ExecutionState::Aborted;

  return std::nullopt;
}

}  // namespace maki
