#pragma once

#include <QDir>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace maki
{
/**
 * @brief Represents a manifest file for a plugin.
 */
class Manifest
{
public:
  struct InstallStep
  {
    QString command;
    QStringList args;
  };

  struct Environment
  {
    QString path;
  };

  QString id;          /// Unique identifier of the plugin.
  QString name;        /// Name of the plugin.
  QString version;     /// Version of the plugin.
  QString entryPoint;  /// Entry point of the plugin.
  QString iconPath;    /// Icon associated with the plugin.
  QString pluginRoot;  /// Path to the plugin.
  QStringList libs;    /// List of libraries required by the plugin.
  Environment env;
  QVector<InstallStep> installationSteps;

  QString pluginPath() const;
  static QString resolveAssetPath(const QDir& assetDir, const QString& path);

  /**
   * @brief Creates a Manifest object from JSON data.
   *
   * @param rootPath The path to the manifest file.
   * @param data The JSON data containing the manifest information.
   * @return A Manifest object populated with the data.
   */
  static Manifest fromJson(const QString& rootPath, const QJsonObject& data);
};

}  // namespace maki
