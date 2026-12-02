#pragma once

#include "pipeline_action.h"
#include "pipeline_artifact.h"

class KodaGenerator;

class GenerateKodaAction : public maki::IPipelineAction
{
public:
  GenerateKodaAction(KodaGenerator* generator);
  QString id() const override;
  QString displayName() const override;
  QStringList consumes() const override;
  QStringList produces() const override;
  QVector<maki::ActionParameter> parameters() const override;
  maki::ResultArtifacts run(const maki::PipelineContext& context, const maki::ValueMap& parameters, maki::IPipeline* pipeline) override;

private:
  KodaGenerator* mGenerator;
};