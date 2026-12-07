#include "node.h"

#include <QGraphicsDropShadowEffect>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QMenu>
#include <QObject>
#include <QPainter>
#include <QStyleOptionGraphicsItem>
#include <QSvgRenderer>
#include <QTimer>
#include <QUndoStack>
#include <QUuid>

#include "app_configs.h"
#include "app_paths.h"
#include "canvas/canvas.h"
#include "canvas/canvas_message.h"
#include "canvas/canvas_view.h"
#include "document/flow_info.h"
#include "document/node_info.h"
#include "document/property_info.h"
#include "keys.h"
#include "logging.h"
#include "macros.h"
#include "system/undo_commands/move_node.h"
#include "system/undo_commands/resize_node.h"
#include "system/undo_commands/set_property.h"
#include "widgets/controls/label_editor.h"

NodeItem::NodeItem(const QString& nodeId, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition, std::shared_ptr<NodeConfig> nodeConfig,
                   QGraphicsItem* parent)
    : NodeBase((!nodeId.isEmpty() && !nodeId.isNull()) ? nodeId : QUuid::createUuid().toString(), info->getnodeId(), nodeConfig, parent)
    , mStorage(info)
    , mSize(mStorage->getSize())
    , mParentNode(nullptr)
    , mChildrenNodes({})
    , mBaseScale(config()->libraryType == Types::LibraryTypes::STRUCTURAL ? mStorage->getScale() : 1.0)
{
  setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsScenePositionChanges);
  setCacheMode(DeviceCoordinateCache);
  setAcceptDrops(config()->libraryType == Types::LibraryTypes::STRUCTURAL);
  setAcceptHoverEvents(config()->libraryType == Types::LibraryTypes::STRUCTURAL);

  // Add icon if it exists
  if (!mStorage->getIcon().isEmpty())
    setIcon(AppPaths::icon(config()->body.iconPath), config()->body.iconColor);

  qreal labelSize = qMax(Fonts::BaseSize, mSize.width() / Fonts::BaseFactor);
  if (const auto* name = getProperty(ConfigKeys::NAME))
    setLabel(name->getvalue()->toStringValue(), labelSize);

  updatePosition(initialPosition - positionAnchor(), Config::NodeMove::Start);
  LOG_DEBUG("{} created at: ({}, {}) with size ({}, {}), scale {} and {} ports", id(), pos().x(), pos().y(), mSize.width(), mSize.height(), baseScale(),
            config()->ports.size());
}

NodeItem::~NodeItem()
{
  if (mControlWidget)
  {
    delete mControlWidget.data();
    mControlWidget = nullptr;
  }
}

int NodeItem::type() const
{
  return Type;
}

Types::LibraryTypes NodeItem::function() const
{
  return config()->libraryType;
}

void NodeItem::createPorts()
{
  for (const auto& port : config()->ports)
    mPorts[{Constants::MAIN_SUB_FLOW, port.type}] = new PortItem(port.type, this);
}

QString NodeItem::nodeName() const
{
  if (const auto* name = getProperty(ConfigKeys::NAME))
    return name->getvalue()->toStringValue();

  return QString();
}

QString NodeItem::nodeType() const
{
  // This should also contain the library to make it unique
  return nodeId();
}

qreal NodeItem::baseScale() const
{
  return mStorage->getScale();
}

VoidResult NodeItem::start()
{
  // updatePosition(snapToGrid(mLastPosition - boundingRect().center(), Config::GRID_SIZE));
  createPorts();
  return VoidResult();
}

QRectF NodeItem::nodeRect() const
{
  return QRectF(0, 0, mSize.width(), mSize.height());
}

QRectF NodeItem::sceneNodeRect() const
{
  return mapRectToScene(nodeRect());
}

QRectF NodeItem::sceneAlignRect() const
{
  return sceneNodeRect();
}

PortItem* NodeItem::getPort(Types::Port type, const QString& subFlowId) const
{
  if (!mPorts.contains({subFlowId, type}))
    return nullptr;

  return mPorts[{subFlowId, type}];
}

void NodeItem::highlight(const QColor& color, const QString& message, int durationMs)
{
  const auto revision = ++mHighlightRevision;

  mHighlightColor = color;
  updateHighlightEffect();

  if (!message.isEmpty())
  {
    if (!mHighlightMessage)
      mHighlightMessage = new CanvasMessage(message, [this]() { dismissHighlight(); }, this);
    else
      mHighlightMessage->setMessage(message);

    mHighlightMessage->show();
    updateHighlightMessagePosition();

    return;
  }

  // A new highlight without a message replaces
  // any previous explicit highlight message.
  if (mHighlightMessage)
    mHighlightMessage->hide();

  QTimer::singleShot(qMax(0, durationMs), &mVisualContext, [this, revision]() {
    if (revision == mHighlightRevision)
      dismissHighlight();
  });
}

void NodeItem::dismissHighlight()
{
  // Invalidate any previous highlight timer.
  ++mHighlightRevision;

  if (mHighlightMessage)
    mHighlightMessage->hide();

  mHighlightColor = QColor{};
  updateHighlightEffect();
}

void NodeItem::placeControl(const QPointF& localPos)
{
  if (!mControlWidget || mControlWidget->scene() != scene())
    return;

  mControlLocalPos = localPos;

  // Controls are independent, top-level scene items.
  mControlWidget->setPos(mapToScene(localPos));
}

void NodeItem::positionControl(const ControlProperties& properties)
{
  if (!mControlWidget || !scene())
    return;

  auto* control = mControlWidget.data();

  constexpr qreal padding = 12.0;

  const auto views = scene()->views();
  CanvasView* view = nullptr;
  if (auto* canvas = qobject_cast<Canvas*>(scene()))
    view = canvas->parentView();

  // ----------------------------------------------------------
  // Scale the control according to the available viewport.
  // ----------------------------------------------------------

  if (properties.fitToViewport)
    control->fitToViewport(view, padding);
  else
    control->setScale(1.0);

  // ----------------------------------------------------------
  // Calculate the preferred attachment position.
  // ----------------------------------------------------------

  placeControl(attachmentPosition(control, nodeRect(), properties.position, properties.fixedPosition));
  if (!view || !properties.fitToViewport)
    return;

  // ----------------------------------------------------------
  // Constrain the control to the visible viewport.
  // ----------------------------------------------------------

  const QRectF available = QRectF(view->viewport()->rect()).adjusted(padding, padding, -padding, -padding);

  if (available.isEmpty())
    return;

  bool invertible = false;
  const QTransform sceneToViewport = view->viewportTransform();
  const QTransform viewportToScene = sceneToViewport.inverted(&invertible);
  if (!invertible)
    return;

  const QRectF bounds = control->deviceTransform(sceneToViewport).mapRect(control->boundingRect());
  const qreal x = std::clamp(bounds.left(), available.left(), std::max(available.left(), available.right() - bounds.width()));
  const qreal y = std::clamp(bounds.top(), available.top(), std::max(available.top(), available.bottom() - bounds.height()));
  const QPointF viewportOffset = QPointF(x, y) - bounds.topLeft();
  const QPointF sceneOffset = viewportToScene.map(viewportOffset) - viewportToScene.map(QPointF());

  // Store the corrected position in node-local coordinates.
  placeControl(mapFromScene(control->pos() + sceneOffset));
}

void NodeItem::updateControlPosition()
{
  if (!mControlWidget || !scene())
    return;

  if (mControlWidget->scene() != scene())
    return;

  positionControl(mControlWidget->properties());

  updateHighlightMessagePosition();
}

void NodeItem::showControls(maki::ControlWidget* controls, const ControlProperties& properties, std::function<void()> onReady)
{
  if (!controls)
  {
    dismissControl();

    if (onReady)
      onReady();

    return;
  }

  if (!scene())
    return;

  const auto revision = ++mControlRevision;

  mControlHighlightColor = properties.highlightColor;
  updateHighlightEffect();

  if (!mControlWidget)
  {
    const auto instance = ++mControlInstance;

    mControlWidget = new CanvasControlWidget([this, instance, context = QPointer<QObject>(&mVisualContext)]() {
      if (!context || instance != mControlInstance)
        return;

      const auto revision = mControlRevision;

      QTimer::singleShot(0, context.data(), [this, revision]() {
        if (revision == mControlRevision)
          dismissControl();
      });
    });

    // Controls remain independent scene items.
    scene()->addItem(mControlWidget);

    mControlWidget->setZValue(10000);
    mControlWidget->hide();

    // --------------------------------------------------------
    // Reposition whenever the canvas viewport changes.
    // --------------------------------------------------------
    if (auto* canvas = qobject_cast<Canvas*>(scene()))
    {
      if (auto* view = canvas->parentView(); view)
      {
        auto* proxy = mControlWidget.data();
        QObject::connect(view, &CanvasView::canvasChanged, proxy, [this, instance, context = QPointer<QObject>(&mVisualContext)]() {
          if (!context || instance != mControlInstance)
            return;

          if (!mControlWidget || !mControlWidget->isVisible())
            return;

          updateControlPosition();
        });
      }
    }
  }

  mControlActive = true;
  mControlWidget->setControlWidget(controls, properties);

  QTimer::singleShot(0, &mVisualContext, [this, revision, onReady = std::move(onReady)]() {
    if (!mControlWidget || revision != mControlRevision)
      return;

    if (!scene() || mControlWidget->scene() != scene())
      return;

    updateControlPosition();

    mControlWidget->show();
    mControlWidget->activate();

    if (revision != mControlRevision)
      return;

    updateHighlightMessagePosition();

    if (onReady)
      onReady();
  });
}

void NodeItem::dismissControl()
{
  // Invalidate pending control callbacks.
  ++mControlRevision;
  ++mControlInstance;

  if (mControlWidget)
  {
    auto proxy = mControlWidget;
    mControlWidget = nullptr;

    if (qobject_cast<LabelEditor*>(proxy->controlWidget()))
      toggleLabelVisibility(Config::VisibilityMode::ForceVisible);

    proxy->hide();

    if (proxy)
      proxy->deleteLater();
  }

  mControlActive = false;
  mControlHighlightColor = QColor{};

  updateHighlightEffect();
  updateHighlightMessagePosition();
}

void NodeItem::hideControl()
{
  if (!hasControl())
    return;

  const auto hiding = (mControlWidget && mControlWidget->hideControl());
  // If we are already hiding, i.e., the control has started to fade, we don't need to dismiss the control
  if (hiding)
    return;

  // Controls that do not fade must be forcefully dismissed
  dismissControl();
}

QRectF NodeItem::focusRect() const
{
  QRectF rect = sceneBoundingRect();

  // Include the node label, if visible.
  if (isLabelVisible())
    rect = rect.united(mapRectToScene(labelBoundingRect()));

  // Controls are independent scene items.
  if (mControlWidget && mControlWidget->isVisible())
    rect = rect.united(mControlWidget->sceneBoundingRect());

  // Include persistent highlight messages.
  if (mHighlightMessage && mHighlightMessage->isVisible())
    rect = rect.united(mHighlightMessage->sceneBoundingRect());

  return rect;
}

bool NodeItem::hasControl()
{
  return mControlActive;
}

void NodeItem::updateHighlightMessagePosition()
{
  if (!mHighlightMessage || !mHighlightMessage->isVisible())
    return;

  QRectF anchor = nodeRect();

  // If a control is displayed, place the message above both
  // the node and the control to avoid overlapping them.
  if (mControlWidget && mControlWidget->isVisible())
  {
    const QRectF controlBounds = mapRectFromItem(mControlWidget.data(), mControlWidget->boundingRect());
    anchor.setTop(qMin(anchor.top(), controlBounds.top()));
  }

  mHighlightMessage->setPos(attachmentPosition(mHighlightMessage, anchor, Config::ControlPosition::Top));
}

QPointF NodeItem::attachmentPosition(const QGraphicsItem* attachment, const QRectF& anchor, Config::ControlPosition position, const QPointF& fixedPosition,
                                     qreal spacing) const
{
  if (!attachment)
    return {};

  // Convert the attachment geometry into node-local coordinates,
  // regardless of whether it is a child or an independent scene item.
  const QPointF origin = mapFromItem(attachment, QPointF{});
  const QRectF bounds = mapRectFromItem(attachment, attachment->boundingRect()).translated(-origin);

  QPointF pos;

  switch (position)
  {
    case Config::ControlPosition::Top:
      pos = {anchor.center().x() - bounds.width() / 2.0, anchor.top() - bounds.height() - spacing};
      break;

    case Config::ControlPosition::Bottom:
      pos = {anchor.center().x() - bounds.width() / 2.0, anchor.bottom() + spacing};
      break;

    case Config::ControlPosition::Left:
      pos = {anchor.left() - bounds.width() - spacing, anchor.center().y() - bounds.height() / 2.0};
      break;

    case Config::ControlPosition::Right:
      pos = {anchor.right() + spacing, anchor.center().y() - bounds.height() / 2.0};
      break;

    case Config::ControlPosition::Fixed:
      return fixedPosition - bounds.center();
  }

  // Account for bounding rectangles whose origin is not (0, 0).
  return pos - bounds.topLeft();
}

void NodeItem::updateHighlightEffect()
{
  // Explicit highlights take priority over control highlights.
  const QColor color = mHighlightColor.isValid() ? mHighlightColor : mControlHighlightColor;
  if (!color.isValid())
  {
    setGraphicsEffect(nullptr);
    update();
    return;
  }

  // Reuse the existing effect whenever possible.
  auto* glow = qobject_cast<QGraphicsDropShadowEffect*>(graphicsEffect());
  if (!glow)
  {
    glow = new QGraphicsDropShadowEffect();
    glow->setOffset(0, 0);
    glow->setBlurRadius(16);

    setGraphicsEffect(glow);
  }

  glow->setColor(color);
  update();
}

void NodeItem::paintDefaultNode(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget)
{
  Q_UNUSED(style);
  Q_UNUSED(widget);

  auto color = getProperty("color");
  auto background = color ? QColor::fromString(color->getvalue()->toStringValue()) : config()->body.backgroundColor;
  const QPen outlinePen = isSelected() ? QPen(Config::HIGHLIGHT, 3.0 / baseScale()) : QPen(Config::FOREGROUND, 1.0 / baseScale());

  NodeBase::paintNode(nodeRect(), background, outlinePen, painter);
}

void NodeItem::paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget)
{
  paintDefaultNode(painter, style, widget);
}

QPainterPath NodeItem::shape() const
{
  QPainterPath path = NodeBase::nodeShape(nodeRect());

  if (!labelBoundingRect().isEmpty())
    path.addRect(labelBoundingRect());

  return path;
}

QVector<PropertyConfig> NodeItem::configurationProperties() const
{
  return config()->properties;
}

QVector<std::shared_ptr<IParameter>> NodeItem::properties() const
{
  return mStorage->getproperties();
}

QVector<std::shared_ptr<IParameter>> NodeItem::fields() const
{
  return mStorage->getfields();
}

QVector<std::shared_ptr<IFlow>> NodeItem::eventConfigs() const
{
  return mStorage->getevents();
}

QVector<std::shared_ptr<IFlow>> NodeItem::flowConfigs() const
{
  return mStorage->getflows();
}

QVector<std::shared_ptr<IFlow>> NodeItem::allEventFlowConfigs() const
{
  return eventConfigs() + flowConfigs();
}

QVector<ControlsConfig> NodeItem::controls() const
{
  return config()->controls;
}

const PropertyInfo* NodeItem::getProperty(const QString& key) const
{
  if (!mStorage)
    return nullptr;

  return mStorage->getProperty(key);
}

void NodeItem::setProperty(const QString& key, const maki::Value& value)
{
  if (!mStorage)
    return;

  LOG_TRACE("Setting property {} of node: {} to {}", key, nodeId(), value.toReadable());
  if (key == ConfigKeys::NAME)
    setLabelName(value.toString());

  if (nodeModified)
    nodeModified(this);

  update();
}

void NodeItem::renameNode()
{
  const QRectF bounds = labelBoundingRect();
  if (bounds.isEmpty())
    return;

  auto* editor = LabelEditor::create(nodeName(), labelFont());
  editor->setFixedWidth(bounds.width());
  editor->finished = [this](const QString& name) {
    if (name.isEmpty())
      return;

    if (auto canvas = qobject_cast<Canvas*>(scene()))
      canvas->undoStack()->push(new SetNodePropertyCommand(id(), ConfigKeys::NAME, maki::Value::createString(name)));
  };

  constexpr QPointF labelOffset{0.5, -0.5};
  showControls(editor, ControlProperties{
                         .fixedPosition = bounds.center() + labelOffset,
                         .position = Config::ControlPosition::Fixed,
                         .fitToViewport = false,
                       });

  toggleLabelVisibility();
  editor->setFocus(Qt::MouseFocusReason);
}

void NodeItem::setEvent(int index, const FlowConfig& event)
{
}

VoidResult NodeItem::setField(const QString& key, const QJsonObject& property)
{
  if (!mStorage)
    return VoidResult::Failed("Storage is not set");

  return VoidResult();
}

VoidResult NodeItem::setField(const QString& key, std::shared_ptr<PropertyInfo> property)
{
  if (!mStorage)
    return VoidResult::Failed("Storage is not set");

  return VoidResult();
}

PropertyInfo NodeItem::getField(const QString& key) const
{
  if (!mStorage)
    return PropertyInfo();

  return mStorage->getField(key);
}

void NodeItem::removeField(const QString& key)
{
  if (!mStorage)
    return;

  mStorage->removeField(key);
}

QVector<NodeItem*> NodeItem::children(const QString& subflow) const
{
  return mChildrenNodes;
}

void NodeItem::addParent(NodeItem* parent, const QString& subflow)
{
  if (!parent)
    return;

  LOG_DEBUG("Setting parent {} of node {}", parent->nodeId(), nodeId());
  mParentNode = parent;
  setZValue(parent->zValue() + 2);

  fitInsideParent(20);
}

void NodeItem::removeParent()
{
  if (!parentNode())
    return;

  LOG_DEBUG("Removing parent {} of node {}", parentNode()->nodeId(), nodeId());
  mParentNode = nullptr;
  setZValue(config()->body.zIndex);
}

void NodeItem::addChild(NodeItem* node, std::shared_ptr<NodeSaveInfo> info)
{
  if (!info)
    return;

  LOG_INFO("{} adding child: {}", id(), info->getid());
  mChildrenNodes.push_back(node);
}

void NodeItem::childRemoved(NodeItem* child)
{
  mChildrenNodes.removeAll(child);
}

NodeItem* NodeItem::parentNode() const
{
  return mParentNode;
}

QString NodeItem::parentSubFlow() const
{
  return mStorage->getParentSubFlow();
}

QString NodeItem::behaviour() const
{
  return config()->behaviour.code;
}

HelpConfig NodeItem::help() const
{
  return config()->help;
}

bool NodeItem::constrainChildren() const
{
  return true;
}

QRectF NodeItem::childAreaSceneRect(const QString& subflow) const
{
  return mapRectToScene(nodeRect());
}

QRectF NodeItem::parentInnerSceneRect(qreal padding) const
{
  if (!parentNode())
    return {};

  return parentNode()->childAreaSceneRect().adjusted(padding, padding, -padding, -padding);
}

// Apply a new logical size to this node in one place
void NodeItem::applySize(const QSizeF& size)
{
  if (size == mSize)
    return;

  prepareGeometryChange();
  mSize = size;
  SaveInfo::instance().setSizeOfNode(id(), size);

  qreal newFontSize = qMax(Fonts::BaseSize, mSize.width() / Fonts::BaseFactor);
  setLabelSize(newFontSize);

  update();
}

// Clamp this node's position so its scene rect stays inside `inner`
QPointF NodeItem::clampPosInside(const QRectF& inner, const QRectF& childSceneRect) const
{
  QPointF posScene = pos();
  QPointF offset = childSceneRect.topLeft() - posScene;  // pos() → top-left

  QPointF newPos = posScene;

  const qreal minX = inner.left() - offset.x();
  const qreal maxX = inner.right() - (childSceneRect.width() + offset.x());
  const qreal minY = inner.top() - offset.y();
  const qreal maxY = inner.bottom() - (childSceneRect.height() + offset.y());

  newPos.setX(std::clamp(newPos.x(), minX, maxX));
  newPos.setY(std::clamp(newPos.y(), minY, maxY));

  return newPos;
}

QSizeF NodeItem::clampSize(qreal width, qreal height) const
{
  if (!parentNode())
    return QSizeF(width, height);

  QRectF inner = parentInnerSceneRect(10);
  if (!inner.isValid())
    return QSizeF(width, height);

  // Where is the child now?
  QRectF childSceneRect = mapRectToScene(boundingRect());
  QPointF currentTopLeft = childSceneRect.topLeft();

  // Max width/height keeping bottom-right within inner
  qreal maxWidth = inner.right() - currentTopLeft.x();
  qreal maxHeight = inner.bottom() - currentTopLeft.y();

  qreal clampedW = qMin(width, qMax<qreal>(0.0, maxWidth));
  qreal clampedH = qMin(height, qMax<qreal>(0.0, maxHeight));

  return QSizeF(clampedW, clampedH);
}

QPointF NodeItem::positionAnchor() const
{
  return NodeItem::nodeRect().center();
}

void NodeItem::fitInsideParent(qreal padding)
{
  const auto* parent = parentNode();
  if (!parent)
    return;

  if (parent->constrainChildren())
  {
    QRectF inner = parentInnerSceneRect(padding);
    if (!inner.isValid())
      return;

    QSizeF currentSize = mSize;
    const qreal maxW = qMax(inner.width(), Config::MINIMUM_NODE_SIZE);
    const qreal maxH = qMax(inner.height(), Config::MINIMUM_NODE_SIZE);

    const qreal newW = qMin(currentSize.width(), maxW);
    const qreal newH = qMin(currentSize.height(), maxH);

    if (newW != currentSize.width() || newH != currentSize.height())
      applySize(QSizeF(newW, newH));
  }

  const QPointF constrained = parent->constrainChildPosition(this, pos());

  if (constrained != pos())
    updatePosition(constrained);
}

void NodeItem::mouseMoveEvent(QGraphicsSceneMouseEvent* event)
{
  if (mIsResizing && (event->modifiers() & Qt::ShiftModifier))
  {
    QPointF delta = event->pos() - mResizeStartMousePos;

    qreal newWidth = qMax(Config::MINIMUM_NODE_SIZE, mResizeStartSize.width() + delta.x());
    qreal newHeight = qMax(Config::MINIMUM_NODE_SIZE, mResizeStartSize.height() + delta.y());

    QSizeF clampedSize = clampSize(newWidth, newHeight);

    applySize(clampedSize);

    // After the parent resizes, keep children inside
    for (auto* child : children())
      if (auto* nodeChild = qgraphicsitem_cast<NodeItem*>(child))
        nodeChild->fitInsideParent(10);
  }
  else
  {
    QGraphicsItem::mouseMoveEvent(event);
  }
}

void NodeItem::mousePressEvent(QGraphicsSceneMouseEvent* event)
{
  mDragStartPos = pos();

  if (event->button() == Qt::LeftButton && flags().testFlag(ItemIsMovable))
    setCursor(Qt::ClosedHandCursor);

  QGraphicsItem::mousePressEvent(event);
}

void NodeItem::mouseReleaseEvent(QGraphicsSceneMouseEvent* event)
{
  if (mIsResizing)
  {
    mIsResizing = false;
    if (auto canvas = qobject_cast<Canvas*>(scene()))
      canvas->undoStack()->push(new ResizeNodeCommand(canvas, id(), mResizeStartSize, mSize));
  }
  else if (pos() != mDragStartPos)
  {
    if (auto canvas = qobject_cast<Canvas*>(scene()))
      canvas->undoStack()->push(new MoveNodeCommand(canvas, id(), mDragStartPos, pos()));

    if (nodeMoved)
      nodeMoved(this, true);
  }

  if (event->button() == Qt::LeftButton && flags().testFlag(ItemIsMovable))
    setCursor(Qt::OpenHandCursor);

  QGraphicsItem::mouseReleaseEvent(event);
}

void NodeItem::mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event)
{
  if (event->button() == Qt::LeftButton && labelBoundingRect().contains(event->pos()) && isLabelVisible())
  {
    renameNode();
    event->accept();
    return;
  }

  QGraphicsItem::mouseDoubleClickEvent(event);
}

void NodeItem::hoverEnterEvent(QGraphicsSceneHoverEvent* event)
{
  setCursor(Qt::OpenHandCursor);
  mHovered = true;
  NodeBase::hoverEnterEvent(event);
  if (nodeHovered)
    nodeHovered(this, true);
}

void NodeItem::hoverLeaveEvent(QGraphicsSceneHoverEvent* event)
{
  setCursor(Qt::ArrowCursor);
  mHovered = false;
  NodeBase::hoverLeaveEvent(event);
  if (nodeHovered)
    nodeHovered(this, false);
}

bool NodeItem::isHovered() const
{
  return mHovered;
}

QVariant NodeItem::itemChange(GraphicsItemChange change, const QVariant& value)
{
  if (change == QGraphicsItem::ItemPositionChange)
  {
    if (const auto* parent = parentNode())
      return parent->constrainChildPosition(this, value.toPointF());
  }
  else if (change == QGraphicsItem::ItemPositionHasChanged)
  {
    updatePosition(value.toPointF());
  }

  return QGraphicsItem::itemChange(change, value);
}

void NodeItem::updatePosition(const QPointF& newPosition, Config::NodeMove reason)
{
  setPos(newPosition);

  QPointF delta = newPosition - mLastPosition;
  for (auto* child : children())
    if (child)
      child->updatePosition(child->pos() + delta, reason);

  mLastPosition = newPosition;
  if (reason != Config::NodeMove::Start)
    updateExtrasPosition(reason);
}

QPointF NodeItem::centerPosition() const
{
  return pos() + nodeRect().center();
}

void NodeItem::setCenterPosition(const QPointF& center)
{
  setPos(center - nodeRect().center());

  mLastPosition = pos();
  updateExtrasPosition(Config::NodeMove::Relayout);
}

void NodeItem::childPositionUpdated(NodeItem* /* child */)
{
}

QPointF NodeItem::constrainChildPosition(const NodeItem* child, const QPointF& proposedPosition) const
{
  if (!child)
    return proposedPosition;

  constexpr qreal padding = 10.0;
  const QRectF allowed = childAreaSceneRect().adjusted(padding, padding, -padding, -padding);

  if (!allowed.isValid())
    return proposedPosition;

  const QRectF childSceneRect = child->sceneBoundingRect();

  // pos() is the scene position for your semantic children because they are
  // not QGraphicsItem children of the parent.
  const QPointF offset = childSceneRect.topLeft() - child->pos();

  QPointF result = proposedPosition;

  const qreal minX = allowed.left() - offset.x();
  const qreal maxX = allowed.right() - childSceneRect.width() - offset.x();
  const qreal minY = allowed.top() - offset.y();
  const qreal maxY = allowed.bottom() - childSceneRect.height() - offset.y();

  // Avoid calling std::clamp with min > max.
  if (minX <= maxX)
    result.setX(std::clamp(result.x(), minX, maxX));

  if (minY <= maxY)
    result.setY(std::clamp(result.y(), minY, maxY));

  return result;
}

void NodeItem::updateExtrasPosition(Config::NodeMove reason)
{
  SaveInfo::instance().setPositionOfNode(id(), pos() + positionAnchor());

  if (auto* parent = parentNode())
    parent->childPositionUpdated(this);

  updateControlPosition();

  if (nodeMoved && reason == Config::NodeMove::User)
    nodeMoved(this, false);
}

// Slots
void NodeItem::onProperties()
{
  // Handle the properties action, e.g., show a dialog to edit properties
}

NodeSaveInfo NodeItem::saveInfo() const
{
  return *mStorage;
}

QPointF NodeItem::edgePointToward(const QPointF& targetScenePos) const
{
  QPointF center = sceneNodeRect().center();
  QPointF dir = targetScenePos - center;

  if (dir.manhattanLength() < 0.001)
    return center;  // avoid divide by zero

  // Normalise and scale
  dir /= std::hypot(dir.x(), dir.y());
  qreal radius = nodeRect().width() / 2.0;
  return center + dir * radius;
}

QVector<TransitionConfig> NodeItem::configTransitions() const
{
  return config()->transitions;
}

std::vector<std::shared_ptr<Flow>> NodeItem::flows() const
{
  return mFlows;
}

PFlow NodeItem::createFlow(std::shared_ptr<FlowSaveInfo> info)
{
  auto exists = maki::findIf(mFlows, [id = info->getid()](const auto& f) { return f->id() == id; });
  if (exists)
    return *exists;

  auto flow = std::make_shared<Flow>(info->getname(), info);
  mFlows.push_back(flow);

  if (flowAdded)
    flowAdded(flow, this);

  return flow;
}

PFlow NodeItem::getFlow(const QString& flowId) const
{
  auto flow = maki::findBy(flows(), &Flow::id, flowId);
  if (flow)
    return *flow;

  return nullptr;
}

void NodeItem::deleteFlow(const QString& flowId)
{
  std::erase_if(mFlows, [&flowId](const std::shared_ptr<Flow>& flow) { return flow->id() == flowId; });
}
