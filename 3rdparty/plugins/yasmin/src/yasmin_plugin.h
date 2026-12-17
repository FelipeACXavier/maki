#pragma once

#include <QObject>

#include "pipeline_action.h"
#include "plugin/iplugin.h"
#include "trace/maki_element_ref.h"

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
  bool setup() override;
  bool tearDown() override;
  void setHostServices(maki::IHostServices* services) override;

  QList<std::shared_ptr<maki::IPipelineAction>> pipelineActions() override;

  // =================================================================
  // For the plugin actions
  Result<maki::PipelineArtifact> generate(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const maki::ValueMap& parameters,
                                          maki::IPipeline* pipeline);

private:
  void buildSettings() override;
};

}  // namespace maki
