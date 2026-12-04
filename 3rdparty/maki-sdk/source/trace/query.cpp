#include "trace/query.h"

namespace maki
{
namespace trace
{
bool Query::matches(const Reference& ref) const noexcept
{
  return (domain.empty() || domain == ref.domain) && (!kind || *kind == ref.kind) && (!artifactId || *artifactId == ref.artifactId) &&
         (!scope || *scope == ref.scope);
}
}  // namespace trace
}  // namespace maki
