#pragma once

#include <QDir>
#include <QMap>
#include <QString>
#include <QVector>

#include "plugin/isettings.h"
#include "plugin/plugin_version.h"
#include "result.h"

namespace maki
{
class Manifest;
}

// A value-only snapshot, never a pointer to a plugin or its UI.
struct PluginSettingsEntry
{
  QString id;
  QString name;
  QString version;
  QString iconPath;
  bool hasDefinitions = false;
  QVector<maki::SettingField> settings;
};

// Owned by PluginManager. Keeps the current schemas in memory and only values on disk.
// The legacy ISettings adapter is temporary, until the SDK lifecycle is refactored.
class PluginSettingsStore : public maki::ISettings
{
public:
  explicit PluginSettingsStore(const QDir& configDir);

  // Called at discovery, even when the plugin is disabled.
  VoidResult discover(const maki::Manifest& manifest);
  VoidResult updateManifest(const maki::Manifest& manifest);

  // Called by PluginManager after definitions are available, BEFORE setup().
  Result<QVector<maki::SettingField>> registerDefinitions(const QString& pluginId, const QVector<maki::SettingField>& definitions);

  QVector<PluginSettingsEntry> entries() const;
  QVector<maki::SettingField> getPluginSettings(const QString& id) const override;

  // Edits are checked against the *current* schema, not a stale dialog snapshot.
  VoidResult validateValues(const QString& pluginId, const maki::ValueMap& values) const;
  VoidResult saveValues(const QString& pluginId, const maki::ValueMap& values);

private:
  QDir mPluginDir;
  QMap<QString, PluginSettingsEntry> mEntries;

  QString filePath(const QString& pluginId) const;
  VoidResult importLegacy(const QString& pluginId, const QString& legacyName) const;
};
