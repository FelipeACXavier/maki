#pragma once

#include <QUndoCommand>

#include "mission_parameter.h"

/**
 * @brief Command to set the propoerty of a node.
 */
class SetNodePropertyCommand : public QUndoCommand
{
public:
  /**
   * @brief Constructs an AddNodeCommand object.
   *
   * @param canvas Pointer to the Canvas where the node will be added.
   * @param desc Description of the node to be added.
   * @param parent Parent command for undo/redo functionality.
   */
  SetNodePropertyCommand(const QString& nodeId, const QString& key, const maki::Value& value, QUndoCommand* parent = nullptr);

  /**
   * @brief Undoes the property setting.
   */
  void undo() override;

  /**
   * @brief Redoes the property setting.
   */
  void redo() override;

private:
  const QString mNodeId;
  const QString mKey;
  const maki::Value mNewValue;
  maki::Value mOldValue;

  maki::Value getOldValue() const;
};
