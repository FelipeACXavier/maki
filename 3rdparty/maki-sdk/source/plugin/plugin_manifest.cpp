#include "plugin/plugin_manifest.h"

#include <QJsonArray>

#include "plugin/keys.h"

namespace maki
{
QString Manifest::pluginPath() const
{
  return pluginRoot + "/" + entryPoint;
}

QString Manifest::resolveAssetPath(const QDir& assetDir, const QString& path)
{
  if (path.isEmpty())
    return QString();

  if (QDir::isAbsolutePath(path))
    return QFileInfo(path).isFile() ? QDir::cleanPath(path) : QString{};

  QDir pluginDir = assetDir;
  pluginDir.cdUp();

  QDir pluginsDir = pluginDir;
  pluginsDir.cdUp();

  const QStringList candidates = {pluginDir.filePath(path), pluginsDir.filePath(path), assetDir.filePath(path)};
  for (const auto& candidate : candidates)
  {
    const QString resolved = QDir::cleanPath(candidate);

    if (QFileInfo(resolved).isFile())
      return resolved;
  }

  return QString();
}

Manifest Manifest::fromJson(const QString& rootPath, const QJsonObject& data)
{
  Manifest manifest;

  if (data.contains(maki::plugin::ID))
    manifest.id = data[maki::plugin::ID].toString();
  if (data.contains(maki::plugin::ID))
    manifest.name = data[maki::plugin::NAME].toString();
  if (data.contains(maki::plugin::VERSION))
    manifest.version = data[maki::plugin::VERSION].toString();
  if (data.contains(maki::plugin::ENTRY_POINT))
    manifest.entryPoint = data[maki::plugin::ENTRY_POINT].toString();
  if (data.contains(maki::plugin::ICON))
    manifest.iconPath = Manifest::resolveAssetPath(rootPath, data[maki::plugin::ICON].toString());

  for (const auto& argument : data[maki::plugin::LIBRARIES].toArray())
    manifest.libs.push_back(argument.toString());

  for (const auto& installation : data[maki::plugin::INSTALLATION].toArray())
  {
    const auto obj = installation.toObject();
    if (!obj.contains(maki::plugin::COMMAND))
      continue;

    InstallStep step;
    step.command = obj[maki::plugin::COMMAND].toString();
    if (obj.contains(maki::plugin::ARGUMENTS))
    {
      QStringList args;
      for (const auto& arg : obj[maki::plugin::ARGUMENTS].toArray())
        args << arg.toString();

      step.args = args;
    }

    manifest.installationSteps.push_back(step);
  }

  if (data.contains(maki::plugin::ENV))
  {
    Environment env;
    const auto obj = data[maki::plugin::ENV].toObject();
    if (obj.contains(maki::plugin::PATH))
      env.path = obj[maki::plugin::PATH].toString();

    manifest.env = env;
  }

  manifest.pluginRoot = rootPath;

  return manifest;
}

}  // namespace maki
