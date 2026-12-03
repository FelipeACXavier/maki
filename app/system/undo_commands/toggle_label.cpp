#include "toggle_label.h"

ToggleLabelCommand::ToggleLabelCommand(Canvas* canvas, const QList<Types::AlignmentNode>& nodeIds, const Config::VisibilityMode mode, QUndoCommand* parent)
    : QUndoCommand(parent)
    , mCanvas(canvas)
    , mNodeIds(nodeIds)
    , mMode(mode)
{
  if (mode == Config::VisibilityMode::ForceVisible)
    setText(QObject::tr("Show node label"));
  else if (mode == Config::VisibilityMode::ForceInvisible)
    setText(QObject::tr("Hide node label"));
  else
    setText(QObject::tr("Toggle node label"));
}

void ToggleLabelCommand::undo()
{
  if (!mCanvas)
    return;

  Config::VisibilityMode mode = Config::VisibilityMode::Toggle;
  if (mode == Config::VisibilityMode::ForceVisible)
    mode = Config::VisibilityMode::ForceInvisible;
  else if (mode == Config::VisibilityMode::ForceInvisible)
    mode = Config::VisibilityMode::ForceVisible;

  for (const auto& item : mNodeIds)
    if (auto* node = mCanvas->findNodeWithId(item.id); node)
      node->toggleLabelVisibility(mode);
}

void ToggleLabelCommand::redo()
{
  if (!mCanvas)
    return;

  for (const auto& item : mNodeIds)
    if (auto* node = mCanvas->findNodeWithId(item.id); node)
      node->toggleLabelVisibility(mMode);
}