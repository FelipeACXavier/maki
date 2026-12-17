#include "observation_node.h"

#include <QPainter>
#include <QSvgRenderer>

#include "canvas/structure/empty_slot.h"
#include "config_table.h"
#include "document/property_info.h"
#include "keys.h"
#include "mission_parameter.h"
#include "style_helpers.h"
#include "widgets/controls/flow_and_cap_call_selector.h"

ObservationNode::ObservationNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition, std::shared_ptr<NodeConfig> nodeConfig,
                                 QGraphicsItem* parent)
    : VerificationNode(id, info, initialPosition, nodeConfig, parent)
{
  setAcceptHoverEvents(true);
  if (const auto* prop = getProperty(ConfigKeys::NAME); prop)
  {
    const auto value = maki::parameterValue(prop);
    if (value.isString())
      mDefaultName = value.toString();
  }

  if (!ensureRenderer())
  {
    mEmptySlot = new EmptySlot(0, this);
    mEmptySlot->clicked = [this](const QPointF& scenePos) {
      if (nodeControlRequested)
        nodeControlRequested(this, scenePos, FlowAndCapCallSelector::create(this->id()));
    };
  }
}

VoidResult ObservationNode::start()
{
  if (mEmptySlot)
  {
    mEmptySlot->setDiameter(nodeRect().width() / 3);
    mEmptySlot->setPos(nodeRect().center());
  }

  return VerificationNode::start();
}

void ObservationNode::createPorts()
{
  mPorts[{Constants::MAIN_SUB_FLOW, Types::Port::OUT}] = new PortItem(Types::Port::OUT, this);
}

QString ObservationNode::defaultName() const
{
  return mDefaultName;
}

void ObservationNode::setProperty(const QString& key, const maki::Value& value)
{
  VerificationNode::setProperty(key, value);
  if (key == ConfigKeys::CAPABILITY && ensureRenderer())
  {
    // Update the renderer icon
    if (mEmptySlot)
    {
      delete mEmptySlot;
      mEmptySlot = nullptr;
    }
  }
}

void ObservationNode::paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget)
{
  NodeItem::paintDefaultNode(painter, style, widget);

  if (mCapabilityRenderer)
  {
    oclero::qlementine::Theme theme;
    if (auto qlementinestyle = oclero::qlementine::appStyle())
      theme = qlementinestyle->theme();

    painter->setPen(QPen(Config::FOREGROUND, 1.0 / baseScale()));
    painter->setBrush(QBrush(theme.neutralColor));

    const auto rect = nodeRect();
    const qreal diameter = rect.width() / 2.5;
    const QRectF r(rect.center().x() - diameter / 2.0, rect.center().y() - diameter / 2.0, diameter, diameter);

    painter->drawEllipse(r);
    paintSvg(mCapabilityRenderer, painter, rect.center(), diameter * 0.8, diameter * 0.8);
  }
}

bool ObservationNode::ensureRenderer()
{
  auto capability = getProperty(ConfigKeys::CAPABILITY);
  if (!capability)
    return false;

  if (auto* value = maki::asValue(capability->getvalue()); value->isRecord())
  {
    auto componentType = maki::recordString(value->toRecord(), ConfigKeys::COMPONENT_TYPE);
    auto eventName = maki::recordString(value->toRecord(), ConfigKeys::EVENT);
    if (eventName.isEmpty() || eventName == Constants::EMPTY_COMBO)
      eventName = maki::recordString(value->toRecord(), ConfigKeys::FLOW);

    auto config = ConfigurationTable::instance().get(componentType);
    if (config && !config->body.iconPath.isEmpty())
    {
      LOG_DEBUG("Using icon: {} ({}) for {}", config->body.iconPath, iconPathFromTheme(config->body.iconPath), componentType);
      if (!mCapabilityRenderer)
        mCapabilityRenderer = new QSvgRenderer(iconPathFromTheme(config->body.iconPath));
      else
        mCapabilityRenderer->load(iconPathFromTheme(config->body.iconPath));

      setProperty(ConfigKeys::NAME, maki::Value::createString(QString("%1 %2 %3").arg(nameFromNodeId(componentType), eventName, defaultName())));
      return true;
    }
    else
    {
      LOG_DEBUG("No configuration for node: {}", componentType);
      setProperty(ConfigKeys::NAME, maki::Value::createString(defaultName()));
    }
  }

  return false;
}

void ObservationNode::mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event)
{
  if (event->button() != Qt::LeftButton)
  {
    NodeItem::mouseDoubleClickEvent(event);
    return;
  }

  if (labelBoundingRect().contains(event->pos()) && isLabelVisible())
  {
    NodeItem::mouseDoubleClickEvent(event);
    return;
  }

  if (nodeControlRequested)
    nodeControlRequested(this, event->scenePos(), FlowAndCapCallSelector::create(id()));

  event->accept();
  return;
}
