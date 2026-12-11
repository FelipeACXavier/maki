#include "ros_parameter_widget.h"

#ifdef MAKI_HAS_RCLCPP
#include "ros_cpp_parameter_backend.h"
#endif

#include <QFile>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace maki
{
namespace
{
constexpr int DataRole = Qt::UserRole;
constexpr char ResponsePrefix[] = "MAKI_ROS_RESPONSE:";
constexpr int RequestTimeoutMs = 30000;

QString stringValue(const QJsonObject& data, const char* key)
{
  return data.value(QLatin1String(key)).toString();
}

QJsonObject itemData(const QTreeWidgetItem* item)
{
  return item ? item->data(0, DataRole).toJsonObject() : QJsonObject{};
}
}  // namespace

RosParameterWidget::RosParameterWidget(bool native, QWidget* parent)
  : QWidget(parent), mNative(native)
{
  auto* layout = new QVBoxLayout(this);
  auto* toolbar = new QHBoxLayout;
  mRefresh = new QPushButton(tr("Refresh"), this);
  mFilter = new QLineEdit(this);
  mFilter->setPlaceholderText(tr("Filter nodes and parameters..."));
  mFilter->setClearButtonEnabled(true);
  toolbar->addWidget(mRefresh);
  toolbar->addWidget(mFilter, 1);
  mBackendLabel = new QLabel(mNative ? tr("rclpy") : tr("rclpy · Docker"), this);
  mBackendLabel->setToolTip(tr("ROS communication backend"));
  toolbar->addWidget(mBackendLabel);
  layout->addLayout(toolbar);

  mTree = new QTreeWidget(this);
  mTree->setColumnCount(4);
  mTree->setHeaderLabels({tr("Node / Parameter"), tr("Type"), tr("Value"), tr("Access")});
  mTree->setAlternatingRowColors(true);
  mTree->setUniformRowHeights(true);
  mTree->setSelectionMode(QAbstractItemView::SingleSelection);
  mTree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
  mTree->header()->resizeSection(0, 260);
  mTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  mTree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
  mTree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
  mTree->header()->setStretchLastSection(false);
  layout->addWidget(mTree, 1);

  mSelection = new QLabel(tr("Select a parameter"), this);
  mSelection->setTextFormat(Qt::PlainText);
  mSelection->setWordWrap(true);
  mDetails = new QLabel(this);
  mDetails->setTextFormat(Qt::PlainText);
  mDetails->setWordWrap(true);
  mDetails->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(mSelection);
  layout->addWidget(mDetails);

  auto* editorLayout = new QHBoxLayout;
  mValue = new QPlainTextEdit(this);
  mValue->setPlaceholderText(tr("JSON value: true, 42, 0.5, \"map\", or [1, 2]"));
  mValue->setMaximumHeight(95);
  mApply = new QPushButton(tr("Apply"), this);
  editorLayout->addWidget(mValue, 1);
  editorLayout->addWidget(mApply, 0, Qt::AlignBottom);
  layout->addLayout(editorLayout);

  mStatus = new QLabel(this);
  mStatus->setTextFormat(Qt::PlainText);
  mStatus->setWordWrap(true);
  mStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(mStatus);

  mProcess = new QProcess(this);
  mProcess->setProcessChannelMode(QProcess::SeparateChannels);
  mTimeout = new QTimer(this);
  mTimeout->setSingleShot(true);

  connect(mRefresh, &QPushButton::clicked, this, &RosParameterWidget::refresh);
  connect(mApply, &QPushButton::clicked, this, &RosParameterWidget::apply);
  connect(mFilter, &QLineEdit::textChanged, this, &RosParameterWidget::filter);
  connect(mTree, &QTreeWidget::itemSelectionChanged, this, &RosParameterWidget::selectionChanged);
  connect(mValue, &QPlainTextEdit::textChanged, this, &RosParameterWidget::updateControls);
  connect(mProcess, &QProcess::readyReadStandardOutput, this, [this] { mOutput += mProcess->readAllStandardOutput(); });
  connect(mProcess, &QProcess::readyReadStandardError, this, [this] { mErrors += mProcess->readAllStandardError(); });
  connect(mProcess, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status) {
    processFinished(status == QProcess::NormalExit ? exitCode : -1);
  });
  connect(mProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart)
      fail(tr("Could not start ROS parameter helper: %1").arg(mProcess->errorString()));
  });
  connect(mTimeout, &QTimer::timeout, this, [this] {
    if (mOperation == Operation::None)
      return;
    mTimedOut = true;
    mProcess->kill();
  });

  QFile script(QStringLiteral(":/maki/ros/ros_parameter_backend.py"));
  if (script.open(QIODevice::ReadOnly))
    mScript = script.readAll();

#ifdef MAKI_HAS_RCLCPP
  if (mNative)
  {
    mCppBackend = new RosCppParameterBackend(this);
    mUseCpp = true;
    mBackendLabel->setText(tr("rclcpp"));
    connect(mCppBackend, &RosCppParameterBackend::responseReady, this,
            &RosParameterWidget::handleResponse, Qt::QueuedConnection);
    connect(mCppBackend, &RosCppParameterBackend::initializationFailed, this,
            [this](const QString& reason) {
      mBackendLabel->setText(tr("rclpy · fallback"));
      mBackendLabel->setToolTip(tr("rclcpp initialization failed: %1").arg(reason));
      if (!mUseCpp)
        return;
      mUseCpp = false;
      // Initialization failure happened before any request could be sent.
      // Retrying here cannot duplicate a parameter update.
      if (mOperation != Operation::None)
      {
        const auto operation = mOperation;
        const auto request = mCppRequest;
        mOperation = Operation::None;
        run(operation, request);
      }
    }, Qt::QueuedConnection);
    mCppBackend->start();
  }
#endif
  updateControls();
  QTimer::singleShot(0, this, &RosParameterWidget::refresh);
}

RosParameterWidget::~RosParameterWidget()
{
#ifdef MAKI_HAS_RCLCPP
  if (mCppBackend)
  {
    disconnect(mCppBackend, nullptr, this, nullptr);
    mCppBackend->stop();
  }
#endif
  mTimeout->stop();
  disconnect(mProcess, nullptr, this, nullptr);
  if (mProcess->state() != QProcess::NotRunning)
  {
    mProcess->kill();
    mProcess->waitForFinished(1000);
  }
}

void RosParameterWidget::refresh()
{
  if (mOperation != Operation::None)
    return;
  run(Operation::List, {{"operation", "list"}});
}

void RosParameterWidget::apply()
{
  if (mOperation != Operation::None)
    return;
  const auto data = itemData(mTree->currentItem());
  if (!data.value("editable").toBool())
    return;
  const auto value = mValue->toPlainText().trimmed();
  if (value.isEmpty() || value == stringValue(data, "value"))
    return;
  run(Operation::Set, {{"operation", "set"},
                       {"node", data.value("node")},
                       {"name", data.value("name")},
                       {"typeId", data.value("typeId")},
                       {"previous", data.value("value")},
                       {"value", value}});
}

void RosParameterWidget::run(Operation operation, const QJsonObject& request)
{
  if (mOperation != Operation::None || mProcess->state() != QProcess::NotRunning)
    return;
  mOperation = operation;
  mTimedOut = false;
  mOutput.clear();
  mErrors.clear();
  updateControls();
  setStatus(operation == Operation::List ? tr("Discovering ROS nodes and parameters...") : tr("Applying parameter..."));

#ifdef MAKI_HAS_RCLCPP
  if (mUseCpp)
  {
    mCppRequest = request;
    if (mCppBackend->submit(request))
      return;
    // The thread did not accept the request (typically initialization failed).
    mUseCpp = false;
    mBackendLabel->setText(tr("rclpy · fallback"));
  }
#endif

  if (mScript.isEmpty())
  {
    fail(tr("ROS parameter helper resource is missing."));
    return;
  }

  // Pass the script as an argument and the request through stdin. In particular,
  // never interpolate node names, parameter names or values into shell commands.
  const QString command = QStringLiteral("source \"/opt/ros/${ROS_DISTRO:-humble}/setup.bash\" >&2 && exec python3 -u -c \"$1\"");
  const QStringList arguments = {"-c", command, "maki_ros_parameters", QString::fromUtf8(mScript)};
  if (mNative)
  {
    mProcess->setProgram("bash");
    mProcess->setArguments(arguments);
  }
  else
  {
    mProcess->setProgram("docker");
    mProcess->setArguments(QStringList{"exec", "-i", "maki_koda_runtime", "bash"} + arguments);
  }

  const auto input = QJsonDocument(request).toJson(QJsonDocument::Compact);
  connect(mProcess, &QProcess::started, this, [this, input] {
    mProcess->write(input);
    mProcess->closeWriteChannel();
  }, Qt::SingleShotConnection);
  mTimeout->start(RequestTimeoutMs);
  mProcess->start();
}

void RosParameterWidget::processFinished(int exitCode)
{
  if (mOperation == Operation::None)
    return;
  mTimeout->stop();
  mOutput += mProcess->readAllStandardOutput();
  mErrors += mProcess->readAllStandardError();
  if (mTimedOut)
  {
    fail(tr("ROS parameter request timed out. Refresh to check the current values."));
    return;
  }

  QJsonParseError parseError;
  QJsonDocument response;
  for (const auto& line : mOutput.split('\n'))
    if (line.startsWith(ResponsePrefix))
      response = QJsonDocument::fromJson(line.mid(sizeof(ResponsePrefix) - 1), &parseError);

  if (exitCode != 0 || !response.isObject())
  {
    QString details = QString::fromUtf8(mErrors).trimmed();
    if (details.isEmpty())
      details = QString::fromUtf8(mOutput).trimmed();
    const auto hint = mNative ? tr("Check ROS and rclpy installation.") : tr("Check that the MAKI ROS runtime container is running.");
    fail(tr("ROS parameter helper failed. %1\n%2").arg(hint, details.left(2000)));
    return;
  }

  handleResponse(response.object());
}

void RosParameterWidget::handleResponse(const QJsonObject& data)
{
  if (mOperation == Operation::None)
    return;
  if (!data.value("ok").toBool())
  {
    fail(stringValue(data, "error"));
    return;
  }

  const auto operation = mOperation;
  mOperation = Operation::None;
  if (operation == Operation::List)
  {
    populate(data);
    updateControls();
  }
  else
  {
    // Never assume the requested value is the current value: refresh after the
    // node has accepted the request. Queue the next process outside finished().
    setStatus(tr("Parameter accepted. Refreshing actual values..."));
    QTimer::singleShot(0, this, &RosParameterWidget::refresh);
  }
}

void RosParameterWidget::fail(const QString& message)
{
  mTimeout->stop();
  // A FailedToStart does not emit started(); disconnect the per-request lambda.
  disconnect(mProcess, &QProcess::started, this, nullptr);
  const bool wasSet = mOperation == Operation::Set;
  mOperation = Operation::None;
  setStatus((wasSet ? tr("Parameter not confirmed: ") : tr("Refresh failed: ")) + message, true);
  updateControls();
}

void RosParameterWidget::populate(const QJsonObject& response)
{
  const QSignalBlocker blocker(mTree);
  mTree->clear();
  QTreeWidgetItem* selected = nullptr;
  int count = 0;
  int errors = 0;
  const auto nodes = response.value("nodes").toArray();
  for (const auto& entry : nodes)
  {
    const auto node = entry.toObject();
    const auto name = stringValue(node, "name");
    auto* parent = new QTreeWidgetItem(mTree, {name});
    const auto parameters = node.value("parameters").toArray();
    parent->setText(2, tr("%1 parameter(s)").arg(parameters.size()));
    const auto error = stringValue(node, "error");
    if (!error.isEmpty())
    {
      ++errors;
      parent->setText(3, tr("Partial / unavailable"));
      for (int column = 0; column < mTree->columnCount(); ++column)
        parent->setToolTip(column, error);
    }
    for (const auto& item : parameters)
    {
      auto parameter = item.toObject();
      parameter.insert("node", name);
      auto* child = new QTreeWidgetItem(parent, {stringValue(parameter, "name"),
                                                 stringValue(parameter, "type"),
                                                 stringValue(parameter, "value"),
                                                 parameter.value("editable").toBool() ? tr("Editable") : tr("Read-only / unset")});
      child->setData(0, DataRole, parameter);
      child->setToolTip(2, stringValue(parameter, "value"));
      child->setToolTip(0, stringValue(parameter, "description"));
      ++count;
      if (name == mSelectedNode && stringValue(parameter, "name") == mSelectedParameter)
        selected = child;
    }
    parent->setExpanded(true);
  }
  filter(mFilter->text());
  if (selected && !selected->isHidden() && !selected->parent()->isHidden())
    mTree->setCurrentItem(selected);
  selectionChanged();
  if (nodes.isEmpty())
    setStatus(tr("No ROS parameter services found. Start a ROS application and click Refresh."));
  else
    setStatus(tr("%1 node(s), %2 parameter(s)%3").arg(nodes.size()).arg(count).arg(errors ? tr(" — %1 node(s) partially unavailable").arg(errors) : QString{}), errors > 0);
}

void RosParameterWidget::filter(const QString& text)
{
  const auto term = text.trimmed();
  for (int i = 0; i < mTree->topLevelItemCount(); ++i)
  {
    auto* node = mTree->topLevelItem(i);
    const bool nodeMatch = node->text(0).contains(term, Qt::CaseInsensitive);
    bool any = nodeMatch;
    for (int j = 0; j < node->childCount(); ++j)
    {
      auto* child = node->child(j);
      const bool match = nodeMatch || child->text(0).contains(term, Qt::CaseInsensitive) ||
                         child->text(1).contains(term, Qt::CaseInsensitive) || child->text(2).contains(term, Qt::CaseInsensitive);
      child->setHidden(!match);
      any |= match;
    }
    node->setHidden(!any);
  }
  if (auto* item = mTree->currentItem(); item && (item->isHidden() || (item->parent() && item->parent()->isHidden())))
  {
    mTree->setCurrentItem(nullptr);
    selectionChanged();
  }
}

void RosParameterWidget::selectionChanged()
{
  const auto data = itemData(mTree->currentItem());
  mSelectedNode = stringValue(data, "node");
  mSelectedParameter = stringValue(data, "name");
  if (data.isEmpty())
  {
    mSelection->setText(tr("Select a parameter"));
    mDetails->clear();
    mValue->clear();
  }
  else
  {
    mSelection->setText(tr("%1 — %2 (%3)").arg(mSelectedNode, mSelectedParameter, stringValue(data, "editType")));
    QStringList details;
    if (!stringValue(data, "description").isEmpty())
      details.append(stringValue(data, "description"));
    if (!stringValue(data, "constraints").isEmpty())
      details.append(stringValue(data, "constraints"));
    if (!data.value("editable").toBool())
      details.append(tr("This parameter cannot be edited."));
    else
      details.append(tr("Edit the JSON value, then click Apply."));
    mDetails->setText(details.join('\n'));
    mValue->setPlainText(stringValue(data, "value"));
  }
  updateControls();
}

void RosParameterWidget::updateControls()
{
  const bool busy = mOperation != Operation::None;
  const auto data = itemData(mTree->currentItem());
  const bool editable = !busy && data.value("editable").toBool();
  mRefresh->setEnabled(!busy);
  mTree->setEnabled(!busy);
  mFilter->setEnabled(!busy);
  mValue->setReadOnly(!editable);
  const auto text = mValue->toPlainText().trimmed();
  mApply->setEnabled(editable && !text.isEmpty() && text != stringValue(data, "value"));
}

void RosParameterWidget::setStatus(const QString& message, bool error)
{
  mStatus->setText((error ? tr("Warning: ") : QString{}) + message);
}

}  // namespace maki
