#pragma once

#include "verification_node.h"

class EmptySlot;
class QSvgRenderer;

class ObservationNode : public VerificationNode
{
public:
  ObservationNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition, std::shared_ptr<NodeConfig> nodeConfig,
                  QGraphicsItem* parent = nullptr);

  void setProperty(const QString& key, const maki::Value& value) override;

  VoidResult start() override;

protected:
  void createPorts() override;

  void paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget) override;
  void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event) override;

private:
  EmptySlot* mEmptySlot = nullptr;
  QSvgRenderer* mCapabilityRenderer = nullptr;
  QString mDefaultName = "";

  bool ensureRenderer();
  QString defaultName() const;
};
