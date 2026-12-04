#pragma once

#include "trace/reference.h"

namespace maki
{
namespace trace
{
enum class LinkRole
{
  Provenance,
  Association
};

// Provenance always points from an input to its generated/derived output.
// Associations (e.g. uses, contains) are inspectable but never traversed by
// default, because they do not establish origin.
struct Link
{
  Reference source;
  Reference target;
  std::string relation = "generated_as";
  LinkRole role = LinkRole::Provenance;

  auto operator<=>(const Link&) const = default;
};
}  // namespace trace
}  // namespace maki
