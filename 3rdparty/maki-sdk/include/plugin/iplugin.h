#pragma once

#include <QDir>
#include <QJsonArray>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QString>

#include "ihost_services.h"
#include "isettings.h"
#include "pipeline_action.h"
#include "plugin_manifest.h"
#include "plugin_version.h"
#include "result.h"

namespace maki
{

class IPlugin
{
public:
  virtual ~IPlugin() = default;

  // =================================================================
  // Purely virtual methods, must be implemented by every plugin
  virtual bool setup() = 0;
  virtual bool tearDown() = 0;
  virtual void setHostServices(maki::IHostServices* services) = 0;
  virtual QList<std::shared_ptr<maki::IPipelineAction>> pipelineActions() = 0;

  // =================================================================
  // Generic setters and getters, shall not be overloaded
  void setManifest(const maki::Manifest& manifest);
  maki::Manifest manifest() const;

  QVector<maki::SettingField> settings() const;

  QDir assetDir() const;
  void setAssetDir(const QDir& dir);

  QString languageName() const;
  PluginVersion version() const;

  virtual void settingsChanged(const QVector<maki::SettingField>& settings);

protected:
  maki::Manifest mManifest = {};               // Plugin manifest, generic
  maki::IHostServices* mServices = nullptr;    // Pointer to the MAKI services
  QVector<maki::SettingField> mSettings = {};  // Collection of plugin settings if they exist
  std::optional<QDir> mAssetDir;               // If the plugin contains assets, they can be found here

  /**
   * @brief Gets the setting via its key
   *
   * @param key QString containing the key of the desired setting
   * @return std::optional<maki::SettingField> with the setting field if available and nullopt of failure
   */
  std::optional<maki::SettingField> getSetting(const QString& key) const;

  // =================================================================
  // Optional methods, may be overloaded if needed
  virtual void buildSettings();
};

}  // namespace maki

Q_DECLARE_METATYPE(maki::PluginVersion);

#define MAKI_GENERATORPLUGIN_IID "com.maki.GeneratorPlugin/1.0"
Q_DECLARE_INTERFACE(maki::IPlugin, MAKI_GENERATORPLUGIN_IID)
