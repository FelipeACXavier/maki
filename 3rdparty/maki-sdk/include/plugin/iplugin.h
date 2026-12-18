#pragma once

#include <QDir>
#include <QJsonArray>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QString>

#include "pipeline_action.h"
#include "plugin/ihost_services.h"
#include "plugin/isettings.h"
#include "plugin/plugin_context.h"
#include "plugin/plugin_manifest.h"
#include "plugin/plugin_version.h"
#include "plugin/tool.h"
#include "plugin/view_contribution.h"

namespace maki
{

class IPlugin
{
public:
  virtual ~IPlugin() = default;

  // =================================================================
  // Purely virtual methods, must be implemented by every plugin
  virtual bool setup(const maki::PluginContext& context) = 0;
  virtual bool tearDown() = 0;

  // Different contriutions provided by the plugins
  // By default, plugins do not need to provide any of these contributions
  virtual QVector<plugin::Tool> tools() const;
  virtual QVector<SettingField> settings() const;
  virtual QVector<plugin::ViewContribution> views() const;
  virtual QVector<std::shared_ptr<maki::IPipelineAction>> pipelineActions();

  // =================================================================
  // Generic setters and getters, shall not be overloaded
  maki::IHostServices* services() const;

  void setManifest(const maki::Manifest& manifest);
  maki::Manifest manifest() const;

  QDir assetDir() const;
  void setAssetDir(const QDir& dir);

  QString languageName() const;
  PluginVersion version() const;

  virtual void settingsChanged(const QVector<SettingField>& settings);

protected:
  void applyContext(const PluginContext& context);

  /**
   * @brief Gets the setting via its key
   *
   * @param key QString containing the key of the desired setting
   * @return std::optional<maki::SettingField> with the setting field if available and nullopt of failure
   */
  std::optional<maki::SettingField> getSetting(const QString& key) const;

  virtual void buildSettings(QVector<maki::SettingField>& settings);

private:
  maki::Manifest mManifest = {};               // Plugin manifest, generic
  maki::IHostServices* mServices = nullptr;    // Pointer to the MAKI services
  QVector<maki::SettingField> mSettings = {};  // Collection of plugin settings if they exist
  std::optional<QDir> mAssetDir = {};          // If the plugin contains assets, they can be found here
};

}  // namespace maki

Q_DECLARE_METATYPE(maki::PluginVersion);

#define MAKI_GENERATORPLUGIN_IID "com.maki.GeneratorPlugin/1.0"
Q_DECLARE_INTERFACE(maki::IPlugin, MAKI_GENERATORPLUGIN_IID)
