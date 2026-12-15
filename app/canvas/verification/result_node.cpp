#include "result_node.h"

#include <QPainter>
#include <QSvgRenderer>

#include "mission_parameter.h"
#include "property_info.h"
#include "style_helpers.h"

ResultNode::ResultNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition, std::shared_ptr<NodeConfig> nodeConfig,
                       QGraphicsItem* parent)
    : VerificationNode(id, info, initialPosition, nodeConfig, parent)
{
  ensureRenderer(status());
}

Types::VerificationStatus ResultNode::status() const
{
  if (const auto* status = getProperty("status"); status)
    if (const auto* value = maki::asValue(status->getvalue()); value)
      return Types::VerificationStatusFromString(value->toStringValue());

  return Types::VerificationStatus::NotVerified;
}

void ResultNode::setProperty(const QString& key, const maki::Value& value)
{
  LOG_DEBUG("Setting property: {} to {}", key, value.toReadable());
  if (key == "status")
  {
    const auto status = Types::VerificationStatusFromString(value.toStringValue());
    if (status == Types::VerificationStatus::Unknown)
    {
      LOG_DEBUG("Cannot set verification status to {}", value.toStringValue());
      return;
    }

    ensureRenderer(status);
    update();
  }

  VerificationNode::setProperty(key, value);
}

void ResultNode::paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget)
{
  NodeItem::paintDefaultNode(painter, style, widget);

  if (mStatusRenderer)
  {
    oclero::qlementine::Theme theme;
    if (auto qlementinestyle = oclero::qlementine::appStyle())
      theme = qlementinestyle->theme();

    painter->setPen(QPen(Config::FOREGROUND, 1.0 / baseScale()));
    painter->setBrush(QBrush(theme.neutralColor));

    const auto rect = nodeRect();
    const qreal diameter = rect.width() / 2;
    paintSvg(mStatusRenderer, painter, rect.center() + QPointF{5, 0}, diameter, diameter);
  }
}

void ResultNode::ensureRenderer(Types::VerificationStatus status)
{
  if (!mStatusRenderer)
    mStatusRenderer = new QSvgRenderer(iconPathFromStatus(status));
  else
    mStatusRenderer->load(iconPathFromStatus(status));
}

QString ResultNode::iconPathFromStatus(Types::VerificationStatus status) const
{
  QString icon = "";
  switch (status)
  {
    default:
    case Types::VerificationStatus::NotVerified:
      icon = "result_not_verified";
      break;
    case Types::VerificationStatus::Satisfied:
      icon = "result_satisfied";
      break;
    case Types::VerificationStatus::Checked:
      icon = "result_checked";
      break;
    case Types::VerificationStatus::Violated:
      icon = "result_violated";
      break;
    case Types::VerificationStatus::Inconclusive:
      icon = "result_inconclusive";
      break;
    case Types::VerificationStatus::Error:
      icon = "result_error";
      break;
  }
  return iconPathFromTheme(icon);
}
