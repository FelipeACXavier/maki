#pragma once

#include <set>
#include <string>

#include "trace/link.h"

namespace maki
{
namespace trace
{
// One producer owns each Mapping until publication. Copy/move it into a
// snapshot to freeze its contents. Do not share a mutable Mapping across workers.
class Mapping
{
public:
  static constexpr unsigned int SchemaVersion = 1;

  Mapping(const std::string& id, const std::string& producerId);

  const std::string& id() const noexcept;
  const std::string& producerId() const noexcept;
  const std::set<Reference>& references() const noexcept;
  const std::set<Link>& links() const noexcept;

  // Return true if a new entry was inserted. Invalid input throws
  // std::invalid_argument. Link endpoints are registered automatically.
  bool addReference(const Reference& reference);
  bool addLink(const Link& link);
  bool addLink(const Reference& source, const Reference& target, const std::string& relation = "generated_as", LinkRole role = LinkRole::Provenance);

  void print() const;

private:
  std::string mId;
  std::string mProducerId;
  std::set<Reference> mReferences;
  std::set<Link> mLinks;
};
}  // namespace trace
}  // namespace maki