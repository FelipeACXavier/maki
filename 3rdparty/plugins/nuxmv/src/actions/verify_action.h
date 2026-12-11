#pragma once

#include "pipeline_action.h"
#include "pipeline_artifact.h"

namespace maki
{
class NuxmvPlugin;

class NuxmvVerifyAction : public maki::IPipelineAction
{
public:
  explicit NuxmvVerifyAction(NuxmvPlugin* generator);
  QString id() const override;
  QString displayName() const override;
  QStringList consumes() const override;
  QStringList produces() const override;
  maki::ValueMap defaultParameters() const override;
  QVector<maki::ActionParameter> parameters() const override;
  maki::ResultArtifacts run(const maki::PipelineContext& context, const maki::ValueMap& parameters, maki::IPipeline* pipeline) override;

private:
  NuxmvPlugin* mGenerator;
};
}  // namespace maki
