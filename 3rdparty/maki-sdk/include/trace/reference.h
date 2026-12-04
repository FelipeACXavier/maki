#pragma once

#include <string>

namespace maki
{
namespace trace
{
// All fields participate in identity. Artifact IDs identify immutable outputs,
// not file names or backend names. Scope is optional (e.g. a MAKI flow ID).
struct Reference
{
  std::string domain;
  std::string artifactId;
  std::string kind;
  std::string id;
  std::string scope;

  bool valid() const noexcept;
  auto operator<=>(const Reference&) const = default;
  void print(const std::string& format) const noexcept;
};
}  // namespace trace
}  // namespace maki