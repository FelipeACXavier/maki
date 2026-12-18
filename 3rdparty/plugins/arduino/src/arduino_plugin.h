#pragma once

#include <QDir>
#include <QJsonObject>
#include <QObject>
#include <QProcess>

#include "pipeline_action.h"
#include "plugin/iplugin.h"
#include "plugin/plugin_context.h"

namespace maki
{

class ArduinoPlugin : public QObject, public maki::IPlugin
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID MAKI_GENERATORPLUGIN_IID FILE "arduino.json")
  Q_INTERFACES(maki::IPlugin)

public:
  bool setup(const maki::PluginContext& context) override;
  bool tearDown() override;

  QVector<std::shared_ptr<maki::IPipelineAction>> pipelineActions() override;
  Result<maki::PipelineArtifact> generateCpp(const maki::PipelineArtifact& artifact, const QDir& outputFolder, maki::IPipeline* pipeline);
};

}  // namespace maki
