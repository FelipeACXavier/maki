#pragma once

#include <optional>

#include "trace/reference.h"

namespace maki
{
namespace trace
{
enum class Direction
{
  Upstream,
  Downstream
};

struct Query
{
  std::string domain;  // Empty means any domain.
  std::optional<std::string> kind;
  std::optional<std::string> artifactId;
  std::optional<std::string> scope;
  Direction direction = Direction::Upstream;
  bool includeSelf = true;
  // Stop traversing each path once a matching reference is reached.
  bool stopAtMatch = false;

  bool matches(const trace::Reference& reference) const noexcept;
};
}  // namespace trace
}  // namespace maki