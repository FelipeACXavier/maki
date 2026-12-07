#include "trace/maki_element_ref.h"

#include <stdexcept>

namespace maki
{
std::string_view kindName(MakiElementKind kind) noexcept
{
  switch (kind)
  {
    case MakiElementKind::Node:
      return "node";
    case MakiElementKind::Flow:
      return "flow";
    case MakiElementKind::Transition:
      return "transition";
    case MakiElementKind::Port:
      return "port";
    case MakiElementKind::Property:
      return "property";
    case MakiElementKind::Field:
      return "field";
    case MakiElementKind::Type:
      return "type";
    default:
      return "unknown";
  }
}

MakiElementKind elementKind(std::string_view kind) noexcept
{
  for (const auto candidate : {MakiElementKind::Node, MakiElementKind::Flow, MakiElementKind::Transition, MakiElementKind::Port, MakiElementKind::Property,
                               MakiElementKind::Field, MakiElementKind::Type})
    if (kindName(candidate) == kind)
      return candidate;

  return MakiElementKind::Unknown;
}

trace::Reference makeMakiReference(const MakiElementRef& element, const std::string& modelArtifactId)
{
  trace::Reference result{"maki", modelArtifactId, std::string(kindName(element.kind)), element.id, element.flowId};
  if (!result.valid() || element.documentId.empty() || element.kind == MakiElementKind::Unknown)
    throw std::invalid_argument("Invalid MAKI element reference");

  return result;
}

std::optional<MakiElementRef> asMakiElement(const trace::Reference& ref, const std::string& documentId)
{
  const auto kind = elementKind(ref.kind);
  if (ref.domain != "maki" || !ref.valid() || kind == MakiElementKind::Unknown || documentId.empty())
    return std::nullopt;

  return MakiElementRef{ref.id, ref.scope, kind, documentId};
}
}  // namespace maki
