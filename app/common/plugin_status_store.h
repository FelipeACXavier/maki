#pragma once

#include <QDir>
#include <QString>

#include "result.h"

// Persistent user preference and installation bookkeeping; not runtime state.
class PluginStatusStore
{
public:
  enum class Status
  {
    Unknown,
    Enabled,
    Disabled
  };

  explicit PluginStatusStore(const QDir& configDir);

  Status status(const QString& pluginId) const;
  bool isEnabled(const QString& pluginId) const;
  VoidResult setEnabled(const QString& pluginId, bool enabled);

  QString installedVersion(const QString& pluginId) const;
  VoidResult setInstalledVersion(const QString& pluginId, const QString& version);

  // Import the old name-based enablement setting only if no new preference exists.
  VoidResult importLegacy(const QString& pluginId, const QString& legacyName);

private:
  QString mFilePath;
};
