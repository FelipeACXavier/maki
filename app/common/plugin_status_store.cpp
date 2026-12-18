#include "plugin_status_store.h"

#include <QFileInfo>
#include <QSettings>

#include "app_configs.h"
#include "app_paths.h"
#include "logging.h"

namespace
{
VoidResult syncSettings(QSettings& settings)
{
  const auto directory = QFileInfo(settings.fileName()).absolutePath();

  if (!QDir().mkpath(directory))
    return VoidResult::Failed("Could not create plugin status directory");

  settings.sync();

  if (settings.status() != QSettings::NoError)
    return VoidResult::Failed("Could not save plugin status: {}", settings.fileName());

  return VoidResult();
}
}  // namespace

PluginStatusStore::PluginStatusStore(const QDir& configDir)
    : mFilePath(configDir.filePath("plugins.ini"))
{
}

PluginStatusStore::Status PluginStatusStore::status(const QString& pluginId) const
{
  if (!AppPaths::validStorageKey(pluginId))
    return Status::Unknown;

  QSettings settings(mFilePath, QSettings::IniFormat);

  const auto key = pluginId + "/enabled";

  if (!settings.contains(key))
    return Status::Unknown;

  return settings.value(key).toBool() ? Status::Enabled : Status::Disabled;
}

bool PluginStatusStore::isEnabled(const QString& pluginId) const
{
  if (!AppPaths::validStorageKey(pluginId))
    return false;

  // Newly discovered plugins are enabled by default.
  return status(pluginId) != Status::Disabled;
}

VoidResult PluginStatusStore::setEnabled(const QString& pluginId, bool enabled)
{
  if (!AppPaths::validStorageKey(pluginId))
    return VoidResult::Failed("Invalid plugin ID: {}", pluginId);

  QSettings settings(mFilePath, QSettings::IniFormat);
  settings.setValue(pluginId + "/enabled", enabled);

  return syncSettings(settings);
}

QString PluginStatusStore::installedVersion(const QString& pluginId) const
{
  if (!AppPaths::validStorageKey(pluginId))
    return {};

  QSettings settings(mFilePath, QSettings::IniFormat);

  return settings.value(pluginId + "/installedVersion").toString();
}

VoidResult PluginStatusStore::setInstalledVersion(const QString& pluginId, const QString& version)
{
  if (!AppPaths::validStorageKey(pluginId))
    return VoidResult::Failed("Invalid plugin ID: {}", pluginId);

  QSettings settings(mFilePath, QSettings::IniFormat);
  settings.setValue(pluginId + "/installedVersion", version);

  return syncSettings(settings);
}

VoidResult PluginStatusStore::importLegacy(const QString& pluginId, const QString& legacyName)
{
  if (!AppPaths::validStorageKey(pluginId))
    return VoidResult::Failed("Invalid plugin ID: {}", pluginId);

  QSettings settings(mFilePath, QSettings::IniFormat);

  const auto key = pluginId + "/enabled";

  // Never overwrite an existing preference.
  if (settings.contains(key))
    return VoidResult();

  QSettings old(Config::ORGANIZATION_NAME, Config::APPLICATION_NAME);

  const auto legacyKey = "Plugins/" + legacyName + "/enabled";

  if (!old.contains(legacyKey))
    return VoidResult();

  return setEnabled(pluginId, old.value(legacyKey).toBool());
}