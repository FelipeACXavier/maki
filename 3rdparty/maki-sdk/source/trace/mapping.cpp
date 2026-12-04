#include "trace/mapping.h"

#include <stdexcept>
#include <utility>

#include "logging.h"

namespace maki
{
namespace trace
{
Mapping::Mapping(const std::string& id, const std::string& producerId)
    : mId(id)
    , mProducerId(producerId)
{
  if (mId.empty() || mProducerId.empty())
    throw std::invalid_argument("Mapping requires an ID and producer ID");
}

const std::string& Mapping::id() const noexcept
{
  return mId;
}

const std::string& Mapping::producerId() const noexcept
{
  return mProducerId;
}

const std::set<Reference>& Mapping::references() const noexcept
{
  return mReferences;
}

const std::set<Link>& Mapping::links() const noexcept
{
  return mLinks;
}

bool Mapping::addReference(const Reference& reference)
{
  if (!reference.valid())
    throw std::invalid_argument("Invalid trace reference");

  return mReferences.insert(std::move(reference)).second;
}

bool Mapping::addLink(const Link& link)
{
  if (!link.source.valid() || !link.target.valid() || link.relation.empty() || (link.role != LinkRole::Provenance && link.role != LinkRole::Association))
    throw std::invalid_argument("Invalid trace link");

  addReference(link.source);
  addReference(link.target);

  return mLinks.insert(link).second;
}

bool Mapping::addLink(const Reference& source, const Reference& target, const std::string& relation, LinkRole role)
{
  return addLink(Link{source, target, relation, role});
}

void Mapping::print() const
{
  LOG_DEBUG("Mapping id: {}", id());
  LOG_DEBUG("Producer id: {}", producerId());

  for (const auto& ref : mReferences)
    ref.print("  ");

  for (const auto& link : mLinks)
  {
    LOG_DEBUG("  Link {}", link.relation);
    link.source.print("    ");
    link.target.print("    ");
  }
}
}  // namespace trace
}  // namespace maki