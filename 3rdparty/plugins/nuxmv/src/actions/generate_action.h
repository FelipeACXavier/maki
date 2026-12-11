#pragma once

#include "pipeline_action.h"
#include "pipeline_artifact.h"

namespace maki
{
class NuxmvPlugin;

class GenerateNuxmvAction : public maki::IPipelineAction
{
public:
  GenerateNuxmvAction(NuxmvPlugin* generator);
  QString id() const override;
  QString displayName() const override;
  QStringList consumes() const override;
  QStringList produces() const override;
  maki::ResultArtifacts run(const maki::PipelineContext& context, const maki::ValueMap& parameters, maki::IPipeline* pipeline) override;

private:
  NuxmvPlugin* mGenerator;
};
}  // namespace maki
