#pragma once

#include "verification_node.h"

class SubFlow;

class PropertyScopeNode : public VerificationNode
{
public:
  PropertyScopeNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition, std::shared_ptr<NodeConfig> nodeConfig,
             QGraphicsItem* parent = nullptr);

  VoidResult start() override;
  void updatePosition(const QPointF& position, Config::NodeMove reason = Config::NodeMove::User) override;
  SubFlow* subFlow() const;

  void addChild(NodeItem* node, std::shared_ptr<NodeSaveInfo> info) override;
  void childRemoved(NodeItem* child) override;
  QRectF sceneAlignRect() const override;

  QRectF nodeRect() const override;
  QPainterPath shape() const override;

  static const QString BODY_OPERAND;
  bool isCollapsed() const;

protected:
  QRectF extraBoundingRect() const override;
  QPointF constrainChildPosition(const NodeItem* child, const QPointF& proposedPosition) const override;
  void childPositionUpdated(NodeItem* child) override;
  QRectF childAreaSceneRect(const QString& subflow) const override;
  bool constrainChildren() const override;
  void updateExtrasPosition(Config::NodeMove reason) override;

  void createPorts() override;
  QVariant itemChange(GraphicsItemChange change, const QVariant& value) override;

  void paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget) override;
  void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event) override;

private:
  QPointF collapsedCenterOffset() const;
  void layoutSubFlow();
  void layoutSubFlowMarkers();

  SubFlow* mSubFlow{nullptr};
  bool mLayingOut{false};

  void toggleCollapsed(SubFlow* flow, bool collapsed);
};
