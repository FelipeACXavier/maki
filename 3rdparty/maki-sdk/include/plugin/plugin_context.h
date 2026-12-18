#pragma once

#include <QDir>
#include <QVector>

#include "isettings.h"
#include "plugin/plugin_manifest.h"

namespace maki
{
class IHostServices;

// The plugin copies the context data it needs, not a pointer to this struct.
// services is borrowed and valid through tearDown and instance destruction.
struct PluginContext
{
  Manifest manifest;
  QDir assetDir;
  QVector<SettingField> settings;
  IHostServices* services = nullptr;
};
}  // namespace maki
