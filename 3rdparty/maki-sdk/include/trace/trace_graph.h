#pragma once

#include <map>
#include <set>
#include <vector>

#include "trace/link.h"
#include "trace/mapping.h"
#include "trace/query.h"

namespace maki
{
namespace trace
{
// Immutable after construction; safe for concurrent readers.
class TraceGraph
{
public:
  explicit TraceGraph(const std::vector<Mapping>& mappings);

  bool contains(const Reference& reference) const;
  std::vector<Reference> resolve(const Reference& reference, const Query& query) const;
  std::vector<Link> incoming(const Reference& reference) const;
  std::vector<Link> outgoing(const Reference& reference) const;
  const std::set<Reference>& references() const noexcept;
  const std::set<Link>& links() const noexcept;

private:
  using Index = std::map<Reference, std::vector<Link>>;
  Index mIncoming;
  Index mOutgoing;

  std::set<Link> mLinks;
  std::set<Reference> mReferences;
};
}  // namespace trace
}  // namespace maki