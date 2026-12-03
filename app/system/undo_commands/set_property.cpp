#include "system/undo_commands/set_property.h"

#include "document/save_info.h"

SetNodePropertyCommand::SetNodePropertyCommand(const QString& nodeId, const QString& key, const maki::Value& value, QUndoCommand* parent)
    : QUndoCommand(parent)
    , mNodeId(nodeId)
    , mKey(key)
    , mNewValue(value)
    , mOldValue(getOldValue())
{
  setText(QObject::tr("Set node property '%1'").arg(mKey));
}

maki::Value SetNodePropertyCommand::getOldValue() const
{
  if (auto node = SaveInfo::instance().getNodeWithId(mNodeId))
    if (auto prop = node->getProperty(mKey))
      return *maki::asValue(prop->getvalue());

  return maki::Value{};
}

void SetNodePropertyCommand::undo()
{
  if (auto node = SaveInfo::instance().getNodeWithId(mNodeId))
    node->setProperty(mKey, mOldValue);
}

void SetNodePropertyCommand::redo()
{
  if (auto node = SaveInfo::instance().getNodeWithId(mNodeId))
    node->setProperty(mKey, mNewValue);
}
