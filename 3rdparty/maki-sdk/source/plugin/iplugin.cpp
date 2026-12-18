#include "plugin/iplugin.h"

namespace maki
{
QVector<SettingField> IPlugin::settings() const
{
  return mSettings;
}

QVector<plugin::Tool> IPlugin::tools() const
{
  return {};
}

QVector<plugin::ViewContribution> IPlugin::views() const
{
  return {};
}

QVector<std::shared_ptr<maki::IPipelineAction>> IPlugin::pipelineActions()
{
  return {};
}

void IPlugin::setManifest(const maki::Manifest& manifest)
{
  mManifest = manifest;
}

maki::Manifest IPlugin::manifest() const
{
  return mManifest;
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

maki::IHostServices* IPlugin::services() const
{
  return mServices;
}

void IPlugin::settingsChanged(const QVector<SettingField>& settings)
{
  mSettings = settings;
}

void IPlugin::applyContext(const PluginContext& context)
{
  mManifest = context.manifest;
  mServices = context.services;
  mSettings = context.settings;
  mAssetDir = context.assetDir;
}

std::optional<maki::SettingField> IPlugin::getSetting(const QString& key) const
{
  for (const auto& s : mSettings)
    if (s.getKey() == key)
      return s;

  return std::nullopt;
}

void IPlugin::buildSettings(QVector<maki::SettingField>& /* settings */)
{
}

}  // namespace maki
