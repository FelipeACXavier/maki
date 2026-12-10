#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace maki
{

enum class ExecutionState
{
  Started,
  Succeeded,
  Failed,
  Aborted
};

struct ExecutionEvent
{
  char domain[32]{};
  char artifactId[64]{};
  char kind[32]{};
  char id[256]{};

  ExecutionState state = ExecutionState::Started;
};

std::string_view toString(ExecutionState state);
std::optional<ExecutionState> executionStateFromString(std::string_view state);

}  // namespace maki
