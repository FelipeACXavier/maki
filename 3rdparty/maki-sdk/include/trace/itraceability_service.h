#pragma once

#include "result.h"
#include "trace/maki_element_ref.h"
#include "trace/mapping.h"
#include "trace/query.h"
#include "trace/reference.h"

namespace maki
{
class ITraceabilityService
{
public:
  virtual ~ITraceabilityService() = default;

  virtual std::vector<MakiElementRef> resolveToMaki(const trace::Reference& reference) const = 0;
  virtual std::vector<trace::Reference> resolveFromMaki(const MakiElementRef& source, const trace::Query& query) const = 0;

  virtual VoidResult registerMapping(const trace::Mapping& mapping) const = 0;
};
}  // namespace maki
