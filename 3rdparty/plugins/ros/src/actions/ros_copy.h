#pragma once

#include <QString>
#include <QStringList>
#include <QVariantMap>

#include "pipeline_action.h"
#include "pipeline_artifact.h"
#include "pipeline_context.h"
#include "plugin/ipipeline.h"

namespace maki
{
// TODO: This should be a separate generic action which consumes cpp and any sub-type of "project"
class RosCopySources : public maki::IPipelineAction
{
public:
  RosCopySources();
  QString id() const override;
  QString displayName() const override;
  QStringList consumes() const override;
  QStringList produces() const override;
  maki::ValueMap defaultParameters() const override;
  maki::ResultArtifacts run(const maki::PipelineContext& context, const maki::ValueMap& parameters, maki::IPipeline* pipeline) override;
};
}  // namespace maki
