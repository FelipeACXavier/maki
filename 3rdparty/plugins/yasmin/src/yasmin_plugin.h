#pragma once

#include <QObject>

#include "pipeline_action.h"
#include "plugin/iplugin.h"
#include "plugin/plugin_context.h"

namespace maki
{

class YasminPlugin : public QObject, public maki::IPlugin
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID MAKI_GENERATORPLUGIN_IID FILE "yasmin.json")
  Q_INTERFACES(maki::IPlugin)

public:
  // =================================================================
  // General plugin methods
  bool setup(const maki::PluginContext& context) override;
  bool tearDown() override;

  QList<std::shared_ptr<maki::IPipelineAction>> pipelineActions() override;

  // =================================================================
  // For the plugin actions
  Result<maki::PipelineArtifact> generate(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const maki::ValueMap& parameters,
                                          maki::IPipeline* pipeline);
};

}  // namespace maki
