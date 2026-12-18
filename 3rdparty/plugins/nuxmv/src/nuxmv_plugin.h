#pragma once

#include <QObject>

#include "pipeline_action.h"
#include "plugin/iplugin.h"
#include "plugin/plugin_context.h"

namespace maki
{

struct NuxmvVerificationOptions
{
  bool bmc = false;
  int bound = 40;
  bool coneOfInfluence = true;
#ifdef Q_OS_LINUX
  int memoryMiB = 6144;
  int swapMiB = 1024;
#else
  int memoryMiB = 0;
  int swapMiB = -1;
#endif
};

class NuxmvPlugin : public QObject, public maki::IPlugin
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID MAKI_GENERATORPLUGIN_IID FILE "nuxmv.json")
  Q_INTERFACES(maki::IPlugin)

public:
  // =================================================================
  // General plugin methods
  bool setup(const maki::PluginContext& context) override;
  bool tearDown() override;

  QList<std::shared_ptr<maki::IPipelineAction>> pipelineActions() override;

  // =================================================================
  // For the plugin actions
  VoidResult verify(const maki::PipelineArtifact& artifact, const NuxmvVerificationOptions& options, maki::IPipeline* pipeline);
  Result<maki::PipelineArtifact> generate(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const maki::ValueMap& parameters,
                                          maki::IPipeline* pipeline);

private:
  void buildSettings(QVector<maki::SettingField>& settings) override;
};

}  // namespace maki
