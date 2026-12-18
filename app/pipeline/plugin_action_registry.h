#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QVector>
#include <memory>

#include "result.h"

namespace maki
{
class IPipelineAction;

class PipelineActionRegistry
{
public:
  static PipelineActionRegistry& instance();

  VoidResult registerAction(const QString& pluginId, std::shared_ptr<IPipelineAction> action);
  VoidResult registerActions(const QString& pluginId, const QList<std::shared_ptr<IPipelineAction>>& actions);

  // The registry must be the sole shared_ptr owner before unloading.
  VoidResult canUnregisterPlugin(const QString& pluginId) const;
  VoidResult unregisterPlugin(const QString& pluginId);

  std::shared_ptr<IPipelineAction> action(const QString& id) const;
  QVector<std::shared_ptr<IPipelineAction>> actionsOfPlugin(const QString& pluginId) const;
  QString ownerOf(const QString& id) const;
  bool contains(const QString& id) const;
  void printAll() const;

private:
  struct Entry
  {
    QString owner;
    std::shared_ptr<IPipelineAction> action;
  };

  QMap<QString, Entry> mActions;
};
}  // namespace maki
