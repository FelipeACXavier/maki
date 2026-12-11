#include "ros_graph_widget.h"

#ifdef MAKI_HAS_RCLCPP
#include "ros_cpp_parameter_backend.h"
#endif

#include <QBrush>
#include <QCheckBox>
#include <QFile>
#include <QFontMetrics>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSet>
#include <QPolygonF>
#include <QSplitter>
#include <QTabBar>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace maki
{
namespace
{
constexpr int KeyRole = Qt::UserRole;

QString kindAt(int index)
{
  const QStringList kinds{"node", "topic", "service", "action"};
  return kinds.value(index);
}

QString kindLabel(const QString& kind)
{
  if (kind.isEmpty()) return {};
  return kind.left(1).toUpper() + kind.mid(1);
}

bool incoming(const QString& role)
{
  return role == "Subscriber" || role == "Server";
}

QString selectionKey(const QTreeWidgetItem* item)
{
  return item ? item->data(0, KeyRole).toString() : QString{};
}
}  // namespace

RosGraphWidget::RosGraphWidget(bool native, QWidget* parent)
  : QWidget(parent), mNative(native)
{
  auto* layout = new QVBoxLayout(this);
  auto* toolbar = new QHBoxLayout;
  mRefresh = new QPushButton(tr("Refresh"), this);
  mSearch = new QLineEdit(this);
  mSearch->setPlaceholderText(tr("Filter names, types and connections..."));
  mInternal = new QCheckBox(tr("Show internal"), this);
  mAuto = new QCheckBox(tr("Auto refresh"), this);
  mBackendLabel = new QLabel(native ? tr("rclpy") : tr("rclpy (Docker)"), this);
  toolbar->addWidget(mRefresh);
  toolbar->addWidget(mSearch, 1);
  toolbar->addWidget(mInternal);
  toolbar->addWidget(mAuto);
  toolbar->addWidget(mBackendLabel);
  layout->addLayout(toolbar);

  mTabs = new QTabBar(this);
  mTabs->addTab(tr("Nodes"));
  mTabs->addTab(tr("Topics"));
  mTabs->addTab(tr("Services"));
  mTabs->addTab(tr("Actions"));
  mTabs->setExpanding(false);
  layout->addWidget(mTabs);

  auto* splitter = new QSplitter(Qt::Horizontal, this);
  mTree = new QTreeWidget(splitter);
  mTree->setHeaderLabels({tr("Name"), tr("Type / Role"), tr("Connections")});
  mTree->setAlternatingRowColors(true);
  mTree->setUniformRowHeights(true);
  mTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  mTree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
  mTree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  mTree->setColumnWidth(1, 200);

  auto* diagram = new QWidget(splitter);
  auto* diagramLayout = new QVBoxLayout(diagram);
  diagramLayout->setContentsMargins(0, 0, 0, 0);
  auto* controls = new QHBoxLayout;
  auto* fit = new QPushButton(tr("Fit"), diagram);
  auto* zoomOut = new QPushButton(tr("−"), diagram);
  auto* zoomIn = new QPushButton(tr("+"), diagram);
  controls->addWidget(new QLabel(tr("Connections"), diagram));
  controls->addStretch();
  controls->addWidget(zoomOut);
  controls->addWidget(zoomIn);
  controls->addWidget(fit);
  diagramLayout->addLayout(controls);
  mScene = new QGraphicsScene(this);
  mView = new QGraphicsView(mScene, diagram);
  mView->setRenderHint(QPainter::Antialiasing);
  mView->setDragMode(QGraphicsView::ScrollHandDrag);
  mView->setMinimumWidth(280);
  diagramLayout->addWidget(mView, 1);
  auto* legend = new QLabel(tr("Arrows: publishing or request direction. Select an item to inspect its connections."), diagram);
  legend->setWordWrap(true);
  diagramLayout->addWidget(legend);
  splitter->addWidget(mTree);
  splitter->addWidget(diagram);
  splitter->setStretchFactor(0, 3);
  splitter->setStretchFactor(1, 2);
  layout->addWidget(splitter, 1);
  mStatus = new QLabel(tr("Waiting for ROS discovery..."), this);
  mStatus->setWordWrap(true);
  layout->addWidget(mStatus);

  connect(fit, &QPushButton::clicked, this, &RosGraphWidget::fitDiagram);
  connect(zoomOut, &QPushButton::clicked, this, [this] { mView->scale(0.8, 0.8); });
  connect(zoomIn, &QPushButton::clicked, this, [this] { mView->scale(1.25, 1.25); });
  connect(mRefresh, &QPushButton::clicked, this, &RosGraphWidget::refresh);
  connect(mSearch, &QLineEdit::textChanged, this, &RosGraphWidget::rebuild);
  connect(mInternal, &QCheckBox::toggled, this, &RosGraphWidget::rebuild);
  connect(mTabs, &QTabBar::currentChanged, this, &RosGraphWidget::rebuild);
  connect(mTree, &QTreeWidget::currentItemChanged, this, &RosGraphWidget::drawSelection);

  mAutoTimer = new QTimer(this);
  mAutoTimer->setInterval(5000);
  connect(mAutoTimer, &QTimer::timeout, this, &RosGraphWidget::refresh);
  connect(mAuto, &QCheckBox::toggled, this, [this](bool enabled) {
    if (enabled) { mAutoTimer->start(); refresh(); }
    else mAutoTimer->stop();
  });

  mProcess = new QProcess(this);
  mTimeout = new QTimer(this);
  mTimeout->setSingleShot(true);
  connect(mTimeout, &QTimer::timeout, this, [this] {
    mTimedOut = true;
    mProcess->kill();
  });
  connect(mProcess, &QProcess::started, this, [this] {
    mProcess->write(QByteArrayLiteral("{\"operation\":\"graph\"}"));
    mProcess->closeWriteChannel();
  });
  connect(mProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) fail(mProcess->errorString());
  });
  connect(mProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exitStatus) {
    if (!mBusy) return;
    const auto output = mProcess->readAllStandardOutput();
    const auto errors = mProcess->readAllStandardError();
    if (mTimedOut) { fail(tr("ROS discovery timed out.")); return; }
    const QByteArray prefix("MAKI_ROS_RESPONSE:");
    QJsonDocument response;
    for (const auto& line : output.split('\n'))
      if (line.startsWith(prefix)) response = QJsonDocument::fromJson(line.mid(prefix.size()));
    if (code != 0 || exitStatus != QProcess::NormalExit || !response.isObject())
    {
      fail(tr("ROS graph helper failed. %1\n%2")
           .arg(mNative ? tr("Check your ROS environment.") : tr("Is the runtime container running?"),
                QString::fromUtf8(errors.isEmpty() ? output : errors).left(2000)));
      return;
    }
    acceptSnapshot(response.object());
  });

  QFile script(":/maki/ros/ros_parameter_backend.py");
  if (script.open(QIODevice::ReadOnly)) mScript = script.readAll();

#ifdef MAKI_HAS_RCLCPP
  if (mNative)
  {
    mCppBackend = new RosCppParameterBackend(this);
    mUseCpp = true;
    mAutoTimer->setInterval(2000);
    mBackendLabel->setText(tr("rclcpp"));
    connect(mCppBackend, &RosCppParameterBackend::responseReady, this, &RosGraphWidget::acceptSnapshot, Qt::QueuedConnection);
    connect(mCppBackend, &RosCppParameterBackend::initializationFailed, this, [this](const QString& reason) {
      mBackendLabel->setToolTip(reason);
      if (!mUseCpp) return;
      mUseCpp = false;
      mAutoTimer->setInterval(5000);
      mBackendLabel->setText(tr("rclpy (fallback)"));
      mBusy = false;
      refresh();  // A graph query is read-only and can be retried safely.
    }, Qt::QueuedConnection);
    mCppBackend->start();
  }
#endif
  QTimer::singleShot(0, this, &RosGraphWidget::refresh);
}

RosGraphWidget::~RosGraphWidget()
{
  mAutoTimer->stop();
  mTimeout->stop();
#ifdef MAKI_HAS_RCLCPP
  if (mCppBackend)
  {
    disconnect(mCppBackend, nullptr, this, nullptr);
    mCppBackend->stop();
  }
#endif
  disconnect(mProcess, nullptr, this, nullptr);
  if (mProcess->state() != QProcess::NotRunning)
  {
    mProcess->kill();
    mProcess->waitForFinished(1000);
  }
}

void RosGraphWidget::refresh()
{
  if (mBusy || mProcess->state() != QProcess::NotRunning) return;
  mBusy = true;
  mTimedOut = false;
  mRefresh->setEnabled(false);
  mStatus->setText(tr("Discovering ROS graph..."));
#ifdef MAKI_HAS_RCLCPP
  if (mUseCpp)
  {
    if (mCppBackend->submit({{"operation", "graph"}})) return;
    mUseCpp = false;
    mAutoTimer->setInterval(5000);
    mBackendLabel->setText(tr("rclpy (fallback)"));
  }
#endif
  if (mScript.isEmpty()) { fail(tr("ROS helper resource is missing.")); return; }
  const QString command = QStringLiteral("source \"/opt/ros/${ROS_DISTRO:-humble}/setup.bash\" >&2 && exec python3 -u -c \"$1\"");
  const QStringList args{"-c", command, "maki_ros_graph", QString::fromUtf8(mScript)};
  mProcess->setProgram(mNative ? "bash" : "docker");
  mProcess->setArguments(mNative ? args : QStringList{"exec", "-i", "maki_koda_runtime", "bash"} + args);
  mTimeout->start(30000);
  mProcess->start();
}

void RosGraphWidget::acceptSnapshot(const QJsonObject& response)
{
  if (!mBusy) return;
  if (!response.value("ok").toBool()) { fail(response.value("error").toString()); return; }
  mBusy = false;
  mLastError.clear();
  mTimeout->stop();
  mRefresh->setEnabled(true);
  if (!mHaveSnapshot || response != mSnapshot)
  {
    mHaveSnapshot = true;
    mSnapshot = response;
    mGraph = RosGraphModel::fromSnapshot(response);
    rebuild();
  }
  else mStatus->setText(mSnapshotStatus);
}

void RosGraphWidget::fail(const QString& message)
{
  mBusy = false;
  mTimeout->stop();
  mRefresh->setEnabled(true);
  mLastError = message.isEmpty() ? tr("Unknown error") : message;
  mStatus->setText(tr("Discovery failed: %1%2").arg(mLastError, mHaveSnapshot ? tr(" — showing last snapshot.") : QString{}));
}

void RosGraphWidget::rebuild()
{
  const auto oldKey = selectionKey(mTree->currentItem());
  const auto filter = mSearch->text().trimmed();
  const bool showInternal = mInternal->isChecked();
  const auto kind = kindAt(mTabs->currentIndex());
  const auto matches = [&](const QString& text) { return text.contains(filter, Qt::CaseInsensitive); };
  const auto visibleNode = [&](const QString& node) { return showInternal || !RosGraphModel::internalNode(node); };

  const QSignalBlocker blocker(mTree);
  QSet<QString> expanded;
  for (int i = 0; i < mTree->topLevelItemCount(); ++i)
    if (mTree->topLevelItem(i)->isExpanded()) expanded.insert(selectionKey(mTree->topLevelItem(i)));
  mTree->clear();
  QTreeWidgetItem* selected = nullptr;
  const auto item = [&](QTreeWidgetItem* parent, const QString& key, const QStringList& columns) {
    auto* row = parent ? new QTreeWidgetItem(parent, columns) : new QTreeWidgetItem(mTree, columns);
    row->setData(0, KeyRole, key);
    for (int i = 0; i < columns.size(); ++i) row->setToolTip(i, columns.at(i));
    if (key == oldKey && !selected) selected = row;
    if (expanded.contains(key)) row->setExpanded(true);
    return row;
  };

  int nodes = 0, topics = 0, services = 0, actions = 0, warnings = 0;
  for (auto it = mGraph.nodes.cbegin(); it != mGraph.nodes.cend(); ++it)
  {
    if (!visibleNode(it.key())) continue;
    ++nodes;
    if (!it.value().isEmpty()) ++warnings;
    if (kind != "node") continue;
    const auto interfaces = mGraph.interfacesOf(it.key(), showInternal);
    bool match = matches(it.key());
    for (const auto& interface : interfaces)
      match |= matches(interface.name) || matches(interface.types.join(", "));
    if (!match) continue;
    auto* root = item(nullptr, RosGraphModel::key("node", it.key()),
                      {it.key(), it.value().isEmpty() ? tr("Node") : tr("Partial discovery"), QString::number(interfaces.size())});
    if (!it.value().isEmpty()) root->setToolTip(1, it.value());
    for (const auto& interface : interfaces)
      for (const auto& endpoint : interface.endpoints)
        if (endpoint.node == it.key())
          item(root, RosGraphModel::key(interface.kind, interface.name),
               {interface.name, kindLabel(interface.kind) + " · " + endpoint.role, interface.types.join(", ")});
  }
  for (const auto& interface : mGraph.interfaces)
  {
    if (!showInternal && RosGraphModel::internalInterface(interface)) continue;
    if (interface.kind == "topic") ++topics;
    else if (interface.kind == "service") ++services;
    else if (interface.kind == "action") ++actions;
    if (kind != interface.kind) continue;
    bool match = matches(interface.name) || matches(interface.types.join(", "));
    int endpointCount = 0;
    for (const auto& endpoint : interface.endpoints)
      if (visibleNode(endpoint.node)) { ++endpointCount; match |= matches(endpoint.node) || matches(endpoint.role); }
    if (!match) continue;
    auto* root = item(nullptr, RosGraphModel::key(interface.kind, interface.name),
                      {interface.name, interface.types.join(", "), QString::number(endpointCount)});
    for (const auto& endpoint : interface.endpoints)
      if (visibleNode(endpoint.node))
        item(root, RosGraphModel::key("node", endpoint.node), {endpoint.node, endpoint.role, {}});
  }
  if (!selected && mTree->topLevelItemCount()) selected = mTree->topLevelItem(0);
  if (selected)
  {
    mTree->setCurrentItem(selected);
    if (selected->parent()) selected->parent()->setExpanded(true);
    else if (!mHaveSnapshot || oldKey.isEmpty()) selected->setExpanded(true);
  }
  drawSelection();
  if (mHaveSnapshot)
  {
    mSnapshotStatus = tr("%1 nodes · %2 topics · %3 services · %4 actions%5")
      .arg(nodes).arg(topics).arg(services).arg(actions)
      .arg(warnings ? tr(" · %1 nodes with partial discovery").arg(warnings) : QString{});
    if (!mBusy && mLastError.isEmpty()) mStatus->setText(mSnapshotStatus);
  }
}

void RosGraphWidget::drawSelection()
{
  mScene->clear();
  const auto key = selectionKey(mTree->currentItem());
  if (key.isEmpty())
  {
    auto* label = mScene->addSimpleText(tr("No items to display"), font());
    label->setBrush(palette().text());
    fitDiagram();
    return;
  }
  struct Entry { QString name; QString detail; QString tooltip; };
  QVector<Entry> left, right;
  QString centerName, centerDetail;
  const bool showInternal = mInternal->isChecked();
  if (key.startsWith("node:"))
  {
    centerName = key.mid(5);
    centerDetail = tr("Node");
    for (const auto& interface : mGraph.interfacesOf(centerName, showInternal))
      for (const auto& endpoint : interface.endpoints)
        if (endpoint.node == centerName)
          (incoming(endpoint.role) ? left : right).append({interface.name, kindLabel(interface.kind) + " · " + endpoint.role, interface.types.join("\n")});
  }
  else
  {
    const auto it = mGraph.interfaces.constFind(key);
    if (it == mGraph.interfaces.cend()) return;
    centerName = it->name;
    centerDetail = kindLabel(it->kind) + " · " + it->types.join(", ");
    for (const auto& endpoint : it->endpoints)
      if (showInternal || !RosGraphModel::internalNode(endpoint.node))
        (incoming(endpoint.role) ? right : left).append({endpoint.node, endpoint.role, endpoint.node});
  }
  const qreal width = 250, height = 60, gap = 18, distance = 390;
  const auto textColor = palette().text().color();
  const auto edgeColor = palette().mid().color();
  const auto accent = palette().highlight().color();

  const auto box = [&](qreal x, qreal y, const Entry& entry, bool central) {
    const QRectF rect(x - width / 2, y - height / 2, width, height);
    auto* background = mScene->addRect(rect, QPen(central ? accent : edgeColor, central ? 2 : 1), palette().base());
    background->setToolTip(entry.name + '\n' + entry.detail + '\n' + entry.tooltip);
    QFont titleFont = font();
    titleFont.setBold(true);
    auto* title = mScene->addSimpleText(QFontMetrics(titleFont).elidedText(entry.name, Qt::ElideMiddle, int(width - 20)), titleFont);
    title->setBrush(textColor);
    title->setPos(rect.left() + 10, rect.top() + 8);
    title->setToolTip(background->toolTip());
    auto* detail = mScene->addSimpleText(QFontMetrics(font()).elidedText(entry.detail, Qt::ElideRight, int(width - 20)), font());
    detail->setBrush(textColor);
    detail->setPos(rect.left() + 10, rect.top() + 32);
    detail->setToolTip(background->toolTip());
  };
  const auto arrow = [&](QPointF from, QPointF to) {
    QPainterPath path(from);
    const auto mid = (from.x() + to.x()) / 2;
    path.cubicTo(QPointF(mid, from.y()), QPointF(mid, to.y()), to);
    mScene->addPath(path, QPen(edgeColor, 1.5));
    QPolygonF head;
    head << to << to + QPointF(-10, -5) << to + QPointF(-10, 5);
    mScene->addPolygon(head, QPen(Qt::NoPen), QBrush(edgeColor));
  };
  const auto drawSide = [&](const QVector<Entry>& entries, bool isLeft) {
    const qreal x = isLeft ? -distance : distance;
    for (int i = 0; i < entries.size(); ++i)
    {
      const qreal y = (i - (entries.size() - 1) / 2.0) * (height + gap);
      const qreal centerY = (i + 1.0) * height / (entries.size() + 1.0) - height / 2;
      if (isLeft) arrow(QPointF(x + width / 2, y), QPointF(-width / 2, centerY));
      else arrow(QPointF(width / 2, centerY), QPointF(x - width / 2, y));
      box(x, y, entries.at(i), false);
    }
  };
  drawSide(left, true);
  drawSide(right, false);
  box(0, 0, {centerName, centerDetail, {}}, true);
  fitDiagram();
}

void RosGraphWidget::fitDiagram()
{
  const auto bounds = mScene->itemsBoundingRect().adjusted(-24, -24, 24, 24);
  mScene->setSceneRect(bounds);
  mView->resetTransform();
  if (!bounds.isEmpty())
  {
    mView->fitInView(bounds, Qt::KeepAspectRatio);
    // With many connections, prefer readable text and scrolling over tiny text.
    if (mView->transform().m11() < 0.40)
    {
      mView->resetTransform();
      mView->scale(0.65, 0.65);
      mView->centerOn(0, 0);
    }
  }
}
}  // namespace maki
