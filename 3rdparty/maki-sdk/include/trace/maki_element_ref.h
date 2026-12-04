#pragma once

#include <optional>
#include <string_view>

#include "trace/reference.h"

namespace maki
{
enum class MakiElementKind
{
  Unknown,
  Node,
  Flow,
  Transition,
  Port,
  Property,
  Field,
  Type
};

struct MakiElementRef
{
  std::string id;
  std::string flowId;  // Empty for structural elements.
  MakiElementKind kind = MakiElementKind::Unknown;
  std::string documentId;

  auto operator<=>(const MakiElementRef&) const = default;
};

std::string_view kindName(MakiElementKind kind) noexcept;
MakiElementKind elementKind(std::string_view kind) noexcept;
trace::Reference makeMakiReference(const MakiElementRef& element, const std::string& modelArtifactId);
std::optional<MakiElementRef> asMakiElement(const trace::Reference& reference, const std::string& documentId);
}  // namespace maki
