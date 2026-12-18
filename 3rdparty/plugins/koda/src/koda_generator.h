#pragma once

#include <QDir>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <memory>

#include "pipeline_action.h"
#include "plugin/iplugin.h"
#include "plugin/plugin_context.h"

class INode;
class IFlow;
class DezyneSimulator;

namespace koda
{
struct Error;
}

class KodaGenerator : public QObject, public maki::IPlugin
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID MAKI_GENERATORPLUGIN_IID FILE "koda.json")
  Q_INTERFACES(maki::IPlugin)

public:
  bool setup(const maki::PluginContext& context) override;
  bool tearDown() override;

  QVector<std::shared_ptr<maki::IPipelineAction>> pipelineActions() override;

  Result<maki::PipelineArtifact> generateKoda(const maki::PipelineArtifact& artifact, const maki::ValueMap& parameters, const QDir& outputFolder);

private:
  void buildSettings(QVector<maki::SettingField>& settings) override;
  void publishErrors(const std::vector<koda::Error>& errors) const;
};
