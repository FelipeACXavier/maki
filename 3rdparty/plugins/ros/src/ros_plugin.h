#pragma once

#include <QObject>
#include <QPointer>

#include "pipeline_action.h"
#include "plugin/iplugin.h"
#include "plugin/plugin_context.h"

namespace maki
{
class RosPointCaptureWidget;

class ROSPlugin : public QObject, public maki::IPlugin
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID MAKI_GENERATORPLUGIN_IID FILE "ros.json")
  Q_INTERFACES(maki::IPlugin)

public:
  // =================================================================
  // General plugin methods
  bool setup(const maki::PluginContext& context) override;
  bool tearDown() override;

  QList<std::shared_ptr<maki::IPipelineAction>> pipelineActions() override;

  Result<maki::PipelineArtifact> buildRosProject(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const QString& rosFolder,
                                                 maki::IPipeline* pipeline);
  Result<maki::PipelineArtifact> launchRosProject(const maki::PipelineArtifact& artifact, const QDir& outputFolder, maki::IPipeline* pipeline);

private:
  QPointer<RosPointCaptureWidget> mPointCapture;

  void buildSettings(QVector<maki::SettingField>& settings) override;
  VoidResult launchRviz();
};

}  // namespace maki
