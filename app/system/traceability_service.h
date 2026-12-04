#pragma once

#include <memory>
#include <shared_mutex>
#include <string>
#include <vector>

#include "trace/itraceability_service.h"
#include "trace/trace_graph.h"

namespace maki
{
class TraceabilityService final : public ITraceabilityService
{
public:
  TraceabilityService() = default;

  std::vector<MakiElementRef> resolveToMaki(const trace::Reference& reference) const override;
  std::vector<trace::Reference> resolveFromMaki(const MakiElementRef& source, const trace::Query& query) const override;
  VoidResult registerMapping(const trace::Mapping& mapping) const override;

  void reset(const std::string& documentId);

private:
  mutable std::shared_mutex mMutex;
  mutable std::vector<trace::Mapping> mMappings;
  mutable std::unique_ptr<trace::TraceGraph> mGraph;

  mutable std::string mModelArtifactId;
  std::string mDocumentId;
};

}  // namespace maki