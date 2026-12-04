#include "traceability_service.h"

#include <algorithm>
#include <exception>
#include <mutex>
#include <utility>

#include "logging.h"

namespace maki
{

VoidResult TraceabilityService::registerMapping(const trace::Mapping& mapping) const
{
  std::unique_lock lock(mMutex);

  if (mDocumentId.empty())
    return VoidResult::Failed("Traceability service is not initialized");

  try
  {
    auto modelArtifactId = mModelArtifactId;

    // Automatically discover the MAKI model artifact.
    for (const auto& reference : mapping.references())
    {
      if (reference.domain != "maki")
        continue;

      if (modelArtifactId.empty())
        modelArtifactId = reference.artifactId;
      else if (modelArtifactId != reference.artifactId)
        return VoidResult::Failed("Mapping references a different MAKI model");
    }

    auto mappings = mMappings;

    // Replace the mapping if it was previously registered.
    auto it = std::find_if(mappings.begin(), mappings.end(), [&mapping](const trace::Mapping& existing) { return existing.id() == mapping.id(); });
    if (it != mappings.end())
      *it = mapping;
    else
      mappings.push_back(mapping);

    // Rebuild the graph before committing any changes.
    auto graph = std::make_unique<trace::TraceGraph>(mappings);

    mMappings = std::move(mappings);
    mGraph = std::move(graph);
    mModelArtifactId = std::move(modelArtifactId);

    return VoidResult();
  } catch (const std::exception& exception)
  {
    return VoidResult::Failed(exception.what());
  }
}

std::vector<MakiElementRef> TraceabilityService::resolveToMaki(const trace::Reference& reference) const
{
  std::shared_lock lock(mMutex);
  LOG_DEBUG("Model artifact ID: {}", mModelArtifactId);

  if (!mGraph || mModelArtifactId.empty())
    return {};

  LOG_DEBUG("Graph contains reference: {}", mGraph->contains(reference));
  const auto references = mGraph->resolve(reference, trace::Query{
                                                       .domain = "maki",
                                                       .artifactId = mModelArtifactId,
                                                       .direction = trace::Direction::Upstream,
                                                     });

  LOG_DEBUG("Resolved {} references", references.size());

  std::vector<MakiElementRef> result;
  result.reserve(references.size());

  for (const auto& ref : references)
    if (auto element = asMakiElement(ref, mDocumentId))
      result.push_back(std::move(*element));

  return result;
}

std::vector<trace::Reference> TraceabilityService::resolveFromMaki(const MakiElementRef& source, const trace::Query& query) const
{
  std::shared_lock lock(mMutex);

  if (!mGraph || mModelArtifactId.empty())
    return {};

  if (source.documentId != mDocumentId || source.id.empty() || source.kind == MakiElementKind::Unknown)
    return {};

  auto reference = makeMakiReference(source, mModelArtifactId);

  auto downstreamQuery = query;
  downstreamQuery.direction = trace::Direction::Downstream;

  return mGraph->resolve(reference, downstreamQuery);
}

void TraceabilityService::reset(const std::string& documentId)
{
  std::unique_lock lock(mMutex);

  mMappings.clear();
  mGraph.reset();
  mModelArtifactId.clear();
  mDocumentId = documentId;
}

}  // namespace maki