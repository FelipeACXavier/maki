#pragma once

#include <QUndoCommand>

#include "app_configs.h"
#include "canvas/canvas.h"

/**
 * @brief Command to set the propoerty of a node.
 */
class ToggleLabelCommand : public QUndoCommand
{
public:
  /**
   * @brief Constructs an AddNodeCommand object.
   *
   * @param canvas Pointer to the Canvas where the node will be added.
   * @param desc Description of the node to be added.
   * @param parent Parent command for undo/redo functionality.
   */
  ToggleLabelCommand(Canvas* canvas, const QList<Types::AlignmentNode>& nodeIds, const Config::VisibilityMode mode, QUndoCommand* parent = nullptr);

  /**
   * @brief Undoes the property setting.
   */
  void undo() override;

  /**
   * @brief Redoes the property setting.
   */
  void redo() override;

private:
  Canvas* mCanvas = nullptr;  /// Pointer to the Canvas where the node will be added.
  const QList<Types::AlignmentNode> mNodeIds;
  const Config::VisibilityMode mMode;
};
