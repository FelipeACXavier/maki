#pragma once

#include "behaviour_canvas.h"

class ResultNode;

class VerificationCanvas : public BehaviourCanvas
{
  Q_OBJECT
public:
  VerificationCanvas(std::shared_ptr<FlowSaveInfo> storage, const QString& ownerId, std::shared_ptr<EdgeRouter> router, QObject* parent = nullptr);
  ~VerificationCanvas();

  Types::LibraryTypes type() const override;

  QString requestCreateNode(NodeSaveInfo info, Config::NodeCreation creation) override;
  void requestRemoveNode(NodeSaveInfo info) override;

  void requestCreateTransition(TransitionSaveInfo info) override;
  void requestRemoveTransition(TransitionSaveInfo info) override;

  void onNodeHovered(NodeItem* node, bool entered) override;
};
