#include "ros_point_capture_widget.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSet>
#include <QShowEvent>
#include <QTableWidget>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <cmath>
#include <initializer_list>
#include <numbers>

#include "logging.h"
#include "mission_parameter.h"
#include "plugin/idocument.h"
#include "plugin/ihost_services.h"
#include "plugin/iui.h"
#include "typing/helpers.h"

namespace maki
{
namespace
{
constexpr auto goalPoseType = "robotics::GoalPose";
constexpr auto mapFrame = "map";
constexpr qsizetype maxLineBytes = 16384;

void stopProcess(QProcess* process)
{
  if (process->state() == QProcess::NotRunning)
    return;

  // bash execs the actual process, so termination reaches RViz / rclpy.
  process->terminate();
  if (!process->waitForFinished(3000))
  {
    process->kill();
    process->waitForFinished(1000);
  }
}

void appendError(QByteArray& tail, const QByteArray& chunk)
{
  tail += chunk;
  if (tail.size() > 4096)
    tail = tail.right(4096);
}

QString errorText(const QByteArray& tail, const QString& fallback)
{
  const auto text = QString::fromUtf8(tail).trimmed();
  return text.isEmpty() ? fallback : text;
}

QString nextName(const IDocument& document, const QString& prefix)
{
  QSet<QString> used;
  for (const auto* parameter : document.getparameters())
    if (parameter)
      used.insert(parameter->getname());

  for (int i = 1;; ++i)
  {
    const QString name = prefix + QString::number(i);
    if (!used.contains(name))
      return name;
  }
}

// Verify the actual registered schema, including the inherited Pose fields.
// Do not insert a partially initialized record if a library is absent or changed.
bool isRealRecord(const koda::types::TypeRegistry& registry, const koda::types::TypeReference& type, std::initializer_list<const char*> names)
{
  const auto fields = registry.fieldsOf(type);
  if (fields.size() != names.size())
    return false;

  for (const auto* name : names)
  {
    const auto* field = registry.findField(type, name);
    if (!field || !registry.isAssignable(koda::types::TypeReference::createReal(), field->type))
      return false;
  }
  return true;
}

bool resolveGoalPose(const IDocument& document, koda::types::TypeReference& type)
{
  const auto* registry = document.getTypesRegistry();
  if (!registry)
    return false;
  const auto* definition = registry->findByName(std::string(goalPoseType));
  if (!definition || !definition->isRecord())
    return false;

  type = koda::types::TypeReference::named(definition->name, definition->id);
  if (registry->fieldsOf(type).size() != 2)
    return false;

  const auto* position = registry->findField(type, "position");
  const auto* orientation = registry->findField(type, "orientation");
  return position && orientation && isRealRecord(*registry, position->type, {"x", "y", "z"}) &&
         isRealRecord(*registry, orientation->type, {"x", "y", "z", "w"});
}
}  // namespace

RosPointCaptureWidget::RosPointCaptureWidget(IHostServices* services, const QString& mapFile, bool useSimTime, QWidget* parent)
    : QWidget(parent)
    , mServices(services)
    , mMapFile(mapFile)
{
  auto* layout = new QVBoxLayout(this);
  auto* form = new QFormLayout();
  mPrefix = new QLineEdit("Position", this);
  mPrefix->setValidator(new QRegularExpressionValidator(QRegularExpression("[A-Za-z_][A-Za-z0-9_]*"), mPrefix));
  form->addRow(tr("Parameter prefix"), mPrefix);

  mHeading = new QDoubleSpinBox(this);
  mHeading->setRange(-180.0, 180.0);
  mHeading->setDecimals(2);
  mHeading->setValue(0.0);
  mHeading->setSuffix(tr("°"));
  form->addRow(tr("Goal heading"), mHeading);
  mUseSimTime = new QCheckBox(tr("Use simulation time"), this);
  mUseSimTime->setChecked(useSimTime);
  form->addRow(mUseSimTime);

  auto* mapLabel = new QLabel(mMapFile.isEmpty() ? tr("Live /map topic") : mMapFile, this);
  mapLabel->setWordWrap(true);
  mapLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
  form->addRow(tr("Map"), mapLabel);
  layout->addLayout(form);

  auto* buttons = new QHBoxLayout();
  mStart = new QPushButton(tr("Open RViz"), this);
  mStop = new QPushButton(tr("Stop capture"), this);
  buttons->addWidget(mStart);
  buttons->addWidget(mStop);
  buttons->addStretch();
  layout->addLayout(buttons);

  mStatus = new QLabel(tr("Ready to open RViz"), this);
  mStatus->setWordWrap(true);
  mStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(mStatus);

  mCaptured = new QTableWidget(0, 4, this);
  mCaptured->setHorizontalHeaderLabels({tr("Parameter"), tr("X (m)"), tr("Y (m)"), tr("Heading (°)")});
  mCaptured->setEditTriggers(QAbstractItemView::NoEditTriggers);
  mCaptured->setSelectionBehavior(QAbstractItemView::SelectRows);
  mCaptured->verticalHeader()->hide();
  mCaptured->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  layout->addWidget(mCaptured, 1);

  mListener = new QProcess(this);
  mRviz = new QProcess(this);
  mStartupTimer = new QTimer(this);
  mStartupTimer->setSingleShot(true);
  mStartupTimer->setInterval(15000);

  connect(mStart, &QPushButton::clicked, this, &RosPointCaptureWidget::startCapture);
  connect(mStop, &QPushButton::clicked, this, &RosPointCaptureWidget::stopCapture);
  connect(mStartupTimer, &QTimer::timeout, this,
          [this] { fail(tr("Point capture did not start: %1").arg(errorText(mListenerError, tr("ROS initialization timed out.")))); });
  connect(mListener, &QProcess::readyReadStandardOutput, this, &RosPointCaptureWidget::readPoints);
  connect(mListener, &QProcess::readyReadStandardError, this, [this] { appendError(mListenerError, mListener->readAllStandardError()); });
  connect(mRviz, &QProcess::readyReadStandardOutput, this, [this] { mRviz->readAllStandardOutput(); });
  connect(mRviz, &QProcess::readyReadStandardError, this, [this] { appendError(mRvizError, mRviz->readAllStandardError()); });

  connect(mRviz, &QProcess::started, this, [this] {
    if (!mActive)
      return;
    mStartupTimer->stop();
    mStatus->setText(tr("When the RViz map is visible, press U (Publish Point), then click on the map."));
  });

  connect(mListener, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
    if (mActive && error == QProcess::FailedToStart)
      fail(tr("Could not start ROS point listener: %1").arg(mListener->errorString()));
  });
  connect(mRviz, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
    if (mActive && error == QProcess::FailedToStart)
      fail(tr("Could not start RViz: %1").arg(mRviz->errorString()));
  });

  connect(mListener, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
    if (mActive)
      fail(tr("ROS point listener stopped: %1").arg(errorText(mListenerError, tr("process exited"))));
  });
  connect(mRviz, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
    if (!mActive)
      return;
    if (code != 0 || status != QProcess::NormalExit)
      fail(tr("RViz stopped: %1").arg(errorText(mRvizError, tr("process exited unexpectedly"))));
    else
    {
      stopCapture();
      mStatus->setText(tr("RViz closed. Capture stopped."));
    }
  });
  connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &RosPointCaptureWidget::stopCapture);

  updateButtons();
}

RosPointCaptureWidget::~RosPointCaptureWidget()
{
  // Reject any queued points before shutting down the processes.
  mActive = false;
  mStartupTimer->stop();
  disconnect(mListener, nullptr, this, nullptr);
  disconnect(mRviz, nullptr, this, nullptr);
  stopProcess(mListener);
  stopProcess(mRviz);
}

void RosPointCaptureWidget::showEvent(QShowEvent* event)
{
  QWidget::showEvent(event);
  if (!mAutoStarted)
  {
    mAutoStarted = true;
    startCapture();
  }
}

void RosPointCaptureWidget::closeEvent(QCloseEvent* event)
{
  stopCapture();
  QWidget::closeEvent(event);
}

void RosPointCaptureWidget::startCapture()
{
  if (mActive || mListener->state() != QProcess::NotRunning || mRviz->state() != QProcess::NotRunning)
    return;

  koda::types::TypeReference goalType;
  if (!mServices || !mServices->ui() || !mServices->document() || !resolveGoalPose(*mServices->document(), goalType))
  {
    fail(tr("The robotics::GoalPose type is unavailable or has an incompatible schema. Load the Robotics library."));
    return;
  }
  if (!mPrefix->hasAcceptableInput())
  {
    fail(tr("Enter a valid parameter name prefix."));
    return;
  }

  if (!mMapFile.isEmpty())
  {
    const QFileInfo info(mMapFile);
    if (!info.isFile() || !info.isReadable())
    {
      fail(tr("Could not read the configured map YAML: %1").arg(mMapFile));
      return;
    }
  }

  QFile script(":/maki/ros/ros_point_capture.py");
  QFile config(":/maki/ros/mission_capture.rviz");
  if (!mConfigDirectory.isValid() || !script.open(QIODevice::ReadOnly) || !config.open(QIODevice::ReadOnly))
  {
    fail(tr("Could not open the point-capture resources."));
    return;
  }

  // Isolate this RViz instance from other instances publishing /clicked_point.
  mTopic = "/maki/mission_points_" + QUuid::createUuid().toString(QUuid::Id128);
  mConfigFile = mConfigDirectory.filePath("mission_capture.rviz");
  const auto bytes = config.readAll().replace("@CAPTURE_TOPIC@", mTopic.toUtf8());
  QFile generated(mConfigFile);
  if (!generated.open(QIODevice::WriteOnly | QIODevice::Truncate) || generated.write(bytes) != bytes.size() || !generated.flush())
  {
    fail(tr("Could not write the RViz capture configuration."));
    return;
  }
  generated.close();

  mPending.clear();
  mListenerError.clear();
  mRvizError.clear();
  mReady = false;
  mActive = true;
  updateButtons();
  mStatus->setText(tr("Starting ROS point listener…"));

  // No ROS libraries are linked into Qt for this tool. An event-driven rclpy
  // listener sends one JSON line per click, without parsing ros2 topic echo.
  const QString command = QStringLiteral("source \"/opt/ros/${ROS_DISTRO:-humble}/setup.bash\" >&2 && exec python3 -u -c \"$1\" \"$2\"");
  mListener->setProgram("bash");
  mListener->setArguments({"-c", command, "maki_point_capture", QString::fromUtf8(script.readAll()), mTopic});
  mStartupTimer->start();
  mListener->start();
}

void RosPointCaptureWidget::openRviz()
{
  if (!mActive || mRviz->state() != QProcess::NotRunning)
    return;

  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("QT_QPA_PLATFORM", "xcb");
  mRviz->setProcessEnvironment(environment);

  QFile session(":/maki/ros/ros_rviz_session.py");
  if (!session.open(QIODevice::ReadOnly))
  {
    fail(tr("Could not open the RViz session resource."));
    return;
  }

  // With a configured map the helper starts an isolated map server first,
  // then opens RViz. Without one it simply execs RViz against the live map.
  const QString command = QStringLiteral("source \"/opt/ros/${ROS_DISTRO:-humble}/setup.bash\" >&2 && "
                                         "exec python3 -u -c \"$1\" \"${@:2}\"");
  mRviz->setProgram("bash");
  mRviz->setArguments({"-c", command, "maki_capture_rviz", QString::fromUtf8(session.readAll()), "--config", mConfigFile, "--map-file", mMapFile,
                       "--point-topic", mTopic, "--sim-time", mUseSimTime->isChecked() ? "true" : "false"});
  mStartupTimer->start();
  mStatus->setText(tr("Opening RViz…"));
  mRviz->start();
}

void RosPointCaptureWidget::stopCapture()
{
  mActive = false;
  mReady = false;
  mStartupTimer->stop();
  mPending.clear();
  stopProcess(mListener);
  stopProcess(mRviz);
  updateButtons();
  mStatus->setText(tr("Capture stopped. Previously registered parameters are kept."));
}

void RosPointCaptureWidget::fail(const QString& message)
{
  stopCapture();
  mStatus->setText(message);
  LOG_WARNING("Mission point capture: {}", message);
}

void RosPointCaptureWidget::updateButtons()
{
  mStart->setEnabled(!mActive);
  mStop->setEnabled(mActive);
  mUseSimTime->setEnabled(!mActive);
}

void RosPointCaptureWidget::readPoints()
{
  const auto chunk = mListener->readAllStandardOutput();
  if (!mActive)
    return;

  mPending += chunk;
  auto end = mPending.indexOf('\n');
  while (mActive && end >= 0)
  {
    const auto line = mPending.left(end);
    mPending.remove(0, end + 1);
    if (line.size() > maxLineBytes)
    {
      fail(tr("Invalid oversized message from the ROS point listener."));
      return;
    }

    QJsonParseError error;
    const auto json = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError || !json.isObject())
    {
      fail(tr("Invalid message from the ROS point listener."));
      return;
    }
    const auto object = json.object();
    const auto event = object.value("event").toString();
    if (event == "ready" && !mReady)
    {
      mReady = true;
      openRviz();
    }
    else if (event == "point" && mReady)
    {
      const auto x = object.value("x");
      const auto y = object.value("y");
      const auto z = object.value("z");
      if (x.isDouble() && y.isDouble() && z.isDouble())
        acceptPoint(object.value("frame").toString(), x.toDouble(), y.toDouble(), z.toDouble());
    }
    end = mPending.indexOf('\n');
  }
  if (mActive && mPending.size() > maxLineBytes)
    fail(tr("Invalid incomplete message from the ROS point listener."));
}

void RosPointCaptureWidget::acceptPoint(const QString& frame, double x, double y, double z)
{
  if (!mActive || !mReady)
    return;

  // GoalPose does not store a frame. Never silently treat odom/base_link
  // coordinates as map coordinates.
  if (frame != mapFrame && frame != "/map")
  {
    mStatus->setText(tr("Ignored point in frame '%1'. Set RViz Fixed Frame to map.").arg(frame));
    return;
  }
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
    return;
  if (!mPrefix->hasAcceptableInput())
  {
    mStatus->setText(tr("Ignored point: invalid parameter name prefix."));
    return;
  }

  auto* document = mServices ? mServices->document() : nullptr;
  auto* ui = mServices ? mServices->ui() : nullptr;
  koda::types::TypeReference type;
  if (!document || !ui || !resolveGoalPose(*document, type))
  {
    fail(tr("The active document no longer has the robotics::GoalPose type."));
    return;
  }

  const double heading = mHeading->value();
  const double halfYaw = heading * std::numbers::pi_v<double> / 360.0;
  const auto name = nextName(*document, mPrefix->text());
  MissionParameter parameter;
  parameter.id = koda::types::makeUuid();
  parameter.name = name.toStdString();
  parameter.type = type;

  // A navigation goal lies on the map plane. Publish Point has no heading,
  // so use the selected yaw and construct a unit quaternion.
  parameter.value = Value::createRecord(
    {{"position", Value::createRecord({{"x", Value::createReal(x)}, {"y", Value::createReal(y)}, {"z", Value::createReal(0.0)}})},
     {"orientation", Value::createRecord({{"x", Value::createReal(0.0)},
                                          {"y", Value::createReal(0.0)},
                                          {"z", Value::createReal(std::sin(halfYaw))},
                                          {"w", Value::createReal(std::cos(halfYaw))}})}});

  // QProcess signals execute in this widget's GUI thread. The host can
  // therefore update SaveInfo and the mission-parameter widget synchronously.
  const auto result = ui->registerMissionParameter(parameter);
  if (!result)
  {
    mStatus->setText(tr("Could not register %1: %2").arg(name, QString::fromStdString(result.ErrorMessage())));
    return;
  }

  const int row = mCaptured->rowCount();
  mCaptured->insertRow(row);
  mCaptured->setItem(row, 0, new QTableWidgetItem(name));
  mCaptured->setItem(row, 1, new QTableWidgetItem(QString::number(x, 'f', 3)));
  mCaptured->setItem(row, 2, new QTableWidgetItem(QString::number(y, 'f', 3)));
  mCaptured->setItem(row, 3, new QTableWidgetItem(QString::number(heading, 'f', 2)));
  mCaptured->scrollToBottom();
  mStatus->setText(tr("Added %1. Click another point in RViz.").arg(name));
}
}  // namespace maki
