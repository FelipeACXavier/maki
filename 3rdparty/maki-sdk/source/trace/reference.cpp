#include "trace/reference.h"

#include "logging.h"

namespace maki
{
namespace trace
{
bool Reference::valid() const noexcept
{
  return !domain.empty() && !artifactId.empty() && !kind.empty() && !id.empty();
}

void Reference::print(const std::string& format) const noexcept
{
  LOG_DEBUG("{}Reference {}:", format, id);
  LOG_DEBUG("{}  Artifact: {}", format, artifactId);
  LOG_DEBUG("{}  Kind: {}", format, kind);
  LOG_DEBUG("{}  Scope: {}", format, scope);
  LOG_DEBUG("{}  Domain: {}", format, domain);
}
}  // namespace trace
}  // namespace maki