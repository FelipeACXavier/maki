#include "plugin/iplugin.h"

namespace maki
{
void IPlugin::setManifest(const maki::Manifest& manifest)
{
  mManifest = manifest;
}

maki::Manifest IPlugin::manifest() const
{
  return mManifest;
}

QVector<maki::SettingField> IPlugin::settings() const
{
  return mSettings;
}

QDir IPlugin::assetDir() const
{
  return mAssetDir.value_or(QDir());
}

void IPlugin::setAssetDir(const QDir& dir)
{
  mAssetDir = dir;
}

QString IPlugin::languageName() const
{
  return mManifest.name;
}

PluginVersion IPlugin::version() const
{
  return maki::PluginVersion::fromString(mManifest.version);
}

void IPlugin::settingsChanged(const QVector<maki::SettingField>& settings)
{
  for (auto& setting : mSettings)
    for (const auto& incoming : settings)
    {
      if (setting.getKey() != incoming.getKey())
        continue;

      setting.setValue(incoming.getValue());
      break;  // Update every registered field, not just the first one.
    }
}

std::optional<maki::SettingField> IPlugin::getSetting(const QString& key) const
{
  for (const auto& s : mSettings)
    if (s.getKey() == key)
      return s;

  return std::nullopt;
}

// =================================================================
// Optional methods, may be overloaded if needed
void IPlugin::buildSettings()
{
}
}  // namespace maki
