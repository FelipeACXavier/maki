#include "trace/trace_graph.h"

#include <deque>
#include <stdexcept>

#include "logging.h"

namespace maki
{
namespace trace
{
TraceGraph::TraceGraph(const std::vector<Mapping>& mappings)
{
  std::set<std::string> mappingIds;
  for (const auto& mapping : mappings)
  {
    if (!mappingIds.insert(mapping.id()).second)
      throw std::invalid_argument("Duplicate mapping ID: " + mapping.id());

    mReferences.insert(mapping.references().begin(), mapping.references().end());
    mLinks.insert(mapping.links().begin(), mapping.links().end());
  }

  for (const auto& link : mLinks)
  {
    mOutgoing[link.source].push_back(link);
    mIncoming[link.target].push_back(link);
  }
}

bool TraceGraph::contains(const Reference& reference) const
{
  return mReferences.contains(reference);
}

std::vector<Reference> TraceGraph::resolve(const Reference& reference, const Query& query) const
{
  if (!contains(reference))
    return {};

  const auto& index = query.direction == Direction::Upstream ? mIncoming : mOutgoing;
  std::set<Reference> visited{reference};
  std::set<Reference> result;
  std::deque<Reference> pending{reference};

  while (!pending.empty())
  {
    auto current = std::move(pending.front());
    pending.pop_front();

    if ((query.includeSelf || current != reference) && query.matches(current))
    {
      result.insert(current);
      if (query.stopAtMatch)
        continue;
    }

    const auto it = index.find(current);
    if (it == index.end())
      continue;

    for (const auto& link : it->second)
    {
      if (link.role != LinkRole::Provenance)
        continue;

      const auto& next = query.direction == Direction::Upstream ? link.source : link.target;
      if (visited.insert(next).second)
        pending.push_back(next);
    }
  }

  return {result.begin(), result.end()};
}

std::vector<Link> TraceGraph::incoming(const Reference& reference) const
{
  const auto it = mIncoming.find(reference);
  return it == mIncoming.end() ? std::vector<Link>{} : it->second;
}

std::vector<Link> TraceGraph::outgoing(const Reference& reference) const
{
  const auto it = mOutgoing.find(reference);
  return it == mOutgoing.end() ? std::vector<Link>{} : it->second;
}

const std::set<Reference>& TraceGraph::references() const noexcept
{
  return mReferences;
}

const std::set<Link>& TraceGraph::links() const noexcept
{
  return mLinks;
}
}  // namespace trace
}  // namespace maki