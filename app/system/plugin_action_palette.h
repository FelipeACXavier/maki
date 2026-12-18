#pragma once

#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <functional>
#include <memory>

#include "plugin/plugin_manifest.h"
#include "result.h"

class QWidget;
class SectionWidget;

namespace maki
{
class IPipelineAction;
}

// The executable action registry is separate from the editor's data-only
// definitions. Keep definitions for existing project nodes when unloading;
// remove only the drag/drop palette entries.
class PluginActionPalette final : public QObject
{
  Q_OBJECT

public:
  PluginActionPalette(QWidget& toolbox, std::function<int()> columns, QObject* parent = nullptr);

  VoidResult registerActions(const maki::Manifest& manifest, const QList<std::shared_ptr<maki::IPipelineAction>>& actions);
  void removePlugin(const QString& pluginId);

signals:
  void libraryNodeSelected(const QString& nodeType, const QString& instanceId);

private:
  QPointer<QWidget> mToolbox;
  std::function<int()> mColumns;
  QMap<QString, QPointer<SectionWidget>> mSections;
  QMap<QString, QString> mDefinitionOwners;
};
