#pragma once

#include <string>

#include "trace/mapping.h"

namespace maki
{
namespace trace
{
class MappingWriter
{
public:
  // Disabled writer: allows generation without traceability.
  MappingWriter(const std::string& producerId, const std::string& sourceDomain, const std::string& sourceArtifactId, const std::string& targetDomain,
                const std::string& targetArtifactId);
  virtual ~MappingWriter();

  bool enabled() const noexcept;

  bool link(const std::string& sourceKind, const std::string& sourceId, const std::string& targetKind, const std::string& targetId,
            const std::string& relation = "generated_as", const std::string& sourceScope = {}, const std::string& targetScope = {},
            LinkRole role = LinkRole::Provenance) const;

  bool addSource(const std::string& kind, const std::string& id, const std::string& scope = {}) const;

  bool addTarget(const std::string& kind, const std::string& id, const std::string& scope = {}) const;

  Reference source(const std::string& kind, const std::string& id, const std::string& scope = {}) const;
  Reference target(const std::string& kind, const std::string& id, const std::string& scope = {}) const;

  Mapping* mapping() const;

private:
  Mapping* mMapping = nullptr;

  std::string mSourceDomain;
  std::string mSourceArtifactId;

  std::string mTargetDomain;
  std::string mTargetArtifactId;

  bool isConfigurationValid() const;
};

}  // namespace trace
}  // namespace maki
