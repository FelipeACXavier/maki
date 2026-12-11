#include "result_node.h"

#include <QPainter>

ResultNode::Status ResultNode::status() const
{
  return mStatus;
}

void ResultNode::setResult(Status status, const QString& detail)
{
  mStatus = status;
  setToolTip(detail);
  update();
}

void ResultNode::paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget)
{
  VerificationNode::paint(painter, style, widget);
  QString label;
  QColor color = Config::FOREGROUND;
  switch (mStatus)
  {
    case Status::NotVerified: label = "Not verified"; break;
    case Status::Satisfied: label = "Satisfied"; color = QColor("#24945a"); break;
    case Status::Violated: label = "Violated"; color = QColor("#cc4545"); break;
    case Status::Inconclusive: label = "Inconclusive"; color = QColor("#bc8125"); break;
    case Status::Error: label = "Error"; color = QColor("#cc4545"); break;
  }
  painter->save();
  painter->setPen(color);
  painter->drawText(drawingRect(nodeRect()), Qt::AlignCenter, label);
  painter->restore();
}
