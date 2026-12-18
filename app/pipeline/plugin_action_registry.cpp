#include "plugin_action_registry.h"

#include <QSet>

#include "logging.h"
#include "pipeline_action.h"

namespace
{
QString owned(const QString& text)
{
  return QString(text.constData(), text.size());
}
}  // namespace

namespace maki
{
PipelineActionRegistry& PipelineActionRegistry::instance()
{
  static PipelineActionRegistry registry;
  return registry;
}

VoidResult PipelineActionRegistry::registerAction(const QString& pluginId, std::shared_ptr<IPipelineAction> action)
{
  return registerActions(pluginId, {std::move(action)});
}

VoidResult PipelineActionRegistry::registerActions(const QString& pluginId, const QList<std::shared_ptr<IPipelineAction>>& actions)
{
  if (pluginId.isEmpty())
    return VoidResult::Failed("Empty plugin ID");

  // Validate ALL contributions before modifying the registry.
  QSet<QString> ids;
  QList<QString> keys;
  for (const auto& action : actions)
  {
    if (!action)
      return VoidResult::Failed("Null action contributed by {}", pluginId);
    const auto id = owned(action->id());
    if (id.isEmpty() || ids.contains(id) || mActions.contains(id))
      return VoidResult::Failed("Empty or duplicate pipeline action '{}'", id);
    ids.insert(id);
    keys.append(id);
  }

  for (qsizetype i = 0; i < actions.size(); ++i)
    mActions.insert(keys[i], Entry{owned(pluginId), actions[i]});

  return VoidResult();
}

VoidResult PipelineActionRegistry::canUnregisterPlugin(const QString& pluginId) const
{
  for (auto it = mActions.cbegin(); it != mActions.cend(); ++it)
    if (it->owner == pluginId && it->action.use_count() != 1)
      return VoidResult::Failed("Action '{}' is still referenced ({} owners)", it.key(), it->action.use_count());
  return VoidResult();
}

VoidResult PipelineActionRegistry::unregisterPlugin(const QString& pluginId)
{
  RETURN_ON_FAILURE(canUnregisterPlugin(pluginId));

  for (auto it = mActions.begin(); it != mActions.end();)
    if (it->owner == pluginId)
      it = mActions.erase(it);
    else
      ++it;
  return VoidResult();
}

std::shared_ptr<IPipelineAction> PipelineActionRegistry::action(const QString& id) const
{
  const auto it = mActions.constFind(id);
  return it == mActions.cend() ? nullptr : it->action;
}

QVector<std::shared_ptr<IPipelineAction>> PipelineActionRegistry::actionsOfPlugin(const QString& pluginId) const
{
  QVector<std::shared_ptr<IPipelineAction>> result;
  for (auto it = mActions.cbegin(); it != mActions.cend(); ++it)
    if (it->owner == pluginId)
      result.append(it->action);
  return result;
}

QString PipelineActionRegistry::ownerOf(const QString& id) const
{
  const auto it = mActions.constFind(id);
  return it == mActions.cend() ? QString{} : it->owner;
}

bool PipelineActionRegistry::contains(const QString& id) const
{
  return mActions.contains(id);
}

void PipelineActionRegistry::printAll() const
{
  for (auto it = mActions.cbegin(); it != mActions.cend(); ++it)
    LOG_INFO("{}: {}", it->owner, it.key());
}
}  // namespace maki
