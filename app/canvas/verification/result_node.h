#pragma once

#include "types.h"
#include "verification_node.h"

class QSvgRenderer;

class ResultNode : public VerificationNode
{
public:
  ResultNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition, std::shared_ptr<NodeConfig> nodeConfig,
             QGraphicsItem* parent = nullptr);

  Types::VerificationStatus status() const;
  void setProperty(const QString& key, const maki::Value& value) override;

protected:
  void paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget) override;

private:
  QSvgRenderer* mStatusRenderer = nullptr;

  void ensureRenderer(Types::VerificationStatus status);
  QString iconPathFromStatus(Types::VerificationStatus status) const;
};
