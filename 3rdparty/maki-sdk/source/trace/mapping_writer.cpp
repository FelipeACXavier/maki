#include "trace/mapping_writer.h"

#include <QUuid>
#include <stdexcept>

namespace maki
{
namespace trace
{

MappingWriter::MappingWriter(const std::string& producerId, const std::string& sourceDomain, const std::string& sourceArtifactId,
                             const std::string& targetDomain, const std::string& targetArtifactId)
    : mSourceDomain(sourceDomain)
    , mSourceArtifactId(sourceArtifactId)
    , mTargetDomain(targetDomain)
    , mTargetArtifactId(targetArtifactId)
{
  mMapping = new Mapping(QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString(), producerId);
}

MappingWriter::~MappingWriter()
{
  if (mMapping)
    delete mMapping;
}

Mapping* MappingWriter::mapping() const
{
  return mMapping;
}

bool MappingWriter::enabled() const noexcept
{
  return mMapping != nullptr;
}

Reference MappingWriter::source(const std::string& kind, const std::string& id, const std::string& scope) const
{
  return Reference{
    .domain = mSourceDomain,
    .artifactId = mSourceArtifactId,
    .kind = kind,
    .id = id,
    .scope = scope,
  };
}

Reference MappingWriter::target(const std::string& kind, const std::string& id, const std::string& scope) const
{
  return Reference{
    .domain = mTargetDomain,
    .artifactId = mTargetArtifactId,
    .kind = kind,
    .id = id,
    .scope = scope,
  };
}

bool MappingWriter::link(const std::string& sourceKind, const std::string& sourceId, const std::string& targetKind, const std::string& targetId,
                         const std::string& relation, const std::string& sourceScope, const std::string& targetScope, LinkRole role) const
{
  if (!mMapping)
    return false;

  if (!isConfigurationValid())
    return false;

  return mMapping->addLink(source(sourceKind, sourceId, sourceScope), target(targetKind, targetId, targetScope), relation, role);
}

bool MappingWriter::addSource(const std::string& kind, const std::string& id, const std::string& scope) const
{
  if (!mMapping)
    return false;

  if (!isConfigurationValid())
    return false;

  return mMapping->addReference(source(kind, id, scope));
}

bool MappingWriter::addTarget(const std::string& kind, const std::string& id, const std::string& scope) const
{
  if (!mMapping)
    return false;

  if (!isConfigurationValid())
    return false;

  return mMapping->addReference(target(kind, id, scope));
}

bool MappingWriter::isConfigurationValid() const
{
  return !mSourceDomain.empty() && !mSourceArtifactId.empty() && !mTargetDomain.empty() && !mTargetArtifactId.empty();
}

}  // namespace trace
}  // namespace maki
