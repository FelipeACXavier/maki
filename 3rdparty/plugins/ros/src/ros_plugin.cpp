#include "ros_plugin.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryFile>
#include <csignal>

#include "actions/ros_build.h"
#include "actions/ros_copy.h"
#include "actions/ros_launch.h"
#include "idocument.h"
#include "ilogging.h"
#include "ipipeline.h"
#include "isettings.h"
#include "iui.h"
#include "logging.h"
#include "mission_parameter.h"
#include "pipeline_artifact.h"
#include "result.h"
#include "string_helpers.h"
#include "tools/ros_graph_widget.h"
#include "tools/ros_parameter_widget.h"
#include "tools/ros_point_capture_widget.h"
#include "types.h"
#include "typing/type_registry.h"

namespace maki
{
namespace
{
maki::Value settingValue(const std::optional<SettingField>& setting, const maki::Value& fallback)
{
  return setting ? setting->getValue() : fallback;
}

QString optionalFile(const maki::Value& setting)
{
  const auto path = setting.toString().trimmed();
  return path.isEmpty() ? QString{} : QFileInfo(path).absoluteFilePath();
}

bool readableFile(const QString& path)
{
  const QFileInfo info(path);
  return info.isFile() && info.isReadable();
}

void stopRvizSession(QProcess* process)
{
  if (process->state() == QProcess::NotRunning)
    return;

  process->terminate();
  if (!process->waitForFinished(3000))
  {
    process->kill();
    process->waitForFinished(1000);
  }
}
}  // namespace

bool ROSPlugin::setup()
{
  return true;
}

bool ROSPlugin::tearDown()
{
  if (mPointCapture)
    mPointCapture->stopCapture();

  // The standalone RViz session may also own a temporary map server.
  for (auto* session : findChildren<QProcess*>("ros.rviz_session", Qt::FindDirectChildrenOnly))
    stopRvizSession(session);

  return true;
}

void ROSPlugin::setHostServices(maki::IHostServices* services)
{
  mServices = services;

  if (auto logger = mServices->logger())
  {
    logging::gSourceName = languageName().toStdString();
    logging::gSilentLog = false;
    logger->registerPlugin(languageName(), logging::gLogToStream);
  }

#ifdef RUN_NATIVE
  bool isNative = true;
#else
  bool isNative = false;
#endif
  if (auto ui = mServices->ui())
  {
    QList<maki::Tool> tools{
      maki::Tool{.id = "ros.parameters",
                 .name = "Runtime Parameters",
                 .description = "Inspect and change live ROS 2 node parameters",
                 .implementation =
                   maki::Tool::InternalTool{
                     [isNative](QWidget* parent = nullptr) -> QWidget* { return new RosParameterWidget(isNative, parent); },
                   }},
      maki::Tool{.id = "ros.graph",
                 .name = "ROS Graph Explorer",
                 .description = "Inspect running ROS nodes, topics, services and actions",
                 .implementation =
                   maki::Tool::InternalTool{
                     [isNative](QWidget* parent = nullptr) -> QWidget* { return new RosGraphWidget(isNative, parent); },
                   }},
    };
#ifdef RUN_NATIVE
    tools.append(maki::Tool{
      .id = "ros.mission_points",
      .name = "Mission Point Capture",
      .description = "Open RViz and save clicked map points as navigation mission parameters",
      .implementation =
        maki::Tool::InternalTool{
          [this](QWidget* parent) -> QWidget* {
            const auto mapFile = optionalFile(settingValue(getSetting("mapFile"), maki::Value::createString("")));
            const bool useSimTime = settingValue(getSetting("rvizUseSimTime"), maki::Value::createBool(false)).toBool();
            auto* widget = new RosPointCaptureWidget(mServices, mapFile, useSimTime, parent);
            mPointCapture = widget;
            return widget;
          },
        },
    });
    tools.append(maki::Tool{.id = "rviz",
                            .name = "Rviz",
                            .description = "Open the RVIZ tool in an external window",
                            .implementation = maki::Tool::ExternalTool{
                              [this]() { return launchRviz(); },
                            }});
#endif
    ui->registerTools(languageName(), tools);
  }

  buildSettings();
}

QList<std::shared_ptr<maki::IPipelineAction>> ROSPlugin::pipelineActions()
{
  return {
    std::make_shared<RosCopySources>(),
    std::make_shared<RosBuild>(this),
    std::make_shared<RosLaunch>(this),
  };
}

Result<maki::PipelineArtifact> ROSPlugin::buildRosProject(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const QString& rosFolder,
                                                          maki::IPipeline* pipeline)
{
  if (!artifact.paths.contains("rootDir"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing root folder");
  if (!artifact.metadata.contains("packageName"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing package name");
  if (!artifact.metadata.contains("launchFile"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing launch file");

  const QString projectDir = artifact.paths["rootDir"].toString();

  if (rosFolder.isEmpty())
    return Result<maki::PipelineArtifact>::Failed("buildProject, missing ros folder");

  LOG_DEBUG("Building ROS project in {} with ROS workspace: {}", projectDir, rosFolder);

  const QString rosDistro = qEnvironmentVariable("ROS_DISTRO", "humble");
  const int jobs = qBound(1, settingValue(getSetting("buildJobs"), maki::Value::createInt(4)).toInt(), 64);
  const QString command = QString("source /opt/ros/%1/setup.bash && "
                                  "exec colcon build --symlink-install --parallel-workers %2")
                            .arg(rosDistro)
                            .arg(jobs);

#ifdef RUN_NATIVE
  // Reproduce the bind mount used by Docker.
  const QString sourceDir = QDir(rosFolder).filePath("src");
  const QString packageDir = QDir(sourceDir).filePath("koda_ros");
  const QString targetDir = QDir(projectDir).absolutePath();

  if (!QDir().mkpath(sourceDir))
    return Result<maki::PipelineArtifact>::Failed("buildProject, could not create workspace source folder");

  const QFileInfo packageInfo(packageDir);
  if (packageInfo.isSymLink())
  {
    // Replace the previous link if it points to another project.
    if (packageInfo.symLinkTarget() != targetDir && !QFile::remove(packageDir))
      return Result<maki::PipelineArtifact>::Failed("buildProject, could not remove previous symbolic link");
  }
  else if (packageInfo.exists())
  {
    // Never overwrite an existing regular file or directory.
    if (packageInfo.canonicalFilePath() != QFileInfo(targetDir).canonicalFilePath())
      return Result<maki::PipelineArtifact>::Failed("buildProject, koda_ros already exists and is not a symbolic link");
  }

  if (!QFileInfo(packageDir).exists() && !QFileInfo(packageDir).isSymLink())
    if (!QFile::link(targetDir, packageDir))
      return Result<maki::PipelineArtifact>::Failed("buildProject, could not create symbolic link");
#endif

  pipeline->startGroup("Build ROS");

  auto* generate = new QProcess(this);

#ifdef RUN_NATIVE
  generate->setWorkingDirectory(rosFolder);
  generate->setProgram("bash");
  generate->setArguments({"-ic", command});

  auto environment = QProcessEnvironment::systemEnvironment();

  environment.insert("TERM", "xterm-256color");
  environment.insert("CLICOLOR_FORCE", "1");

  generate->setProcessEnvironment(environment);
#else
  generate->setWorkingDirectory(projectDir);
  generate->setProgram("docker");

  // clang-format off
    generate->setArguments({
      "run",
      "--rm",
      "-u", "felaze",
      "-e", "TERM=xterm-256color",
      "-e", "CLICOLOR_FORCE=1",
      "-v", rosFolder + ":" + rosFolder,
      "-v", projectDir + ":" + rosFolder + "/src/koda_ros",
      "-w", rosFolder,
      "ros2:v1.0.0",
      "bash", "-ic", command,
    });
// clang-format on
#endif

  pipeline->add(generate, maki::OnFail::STOP);
  pipeline->endGroup();

  // Keep the artifact, just append the rosFolder
  auto resultArtifact = artifact;
  resultArtifact.paths["rosFolder"] = rosFolder;

  return resultArtifact;
}

Result<maki::PipelineArtifact> ROSPlugin::launchRosProject(const maki::PipelineArtifact& artifact, const QDir& outputFolder, maki::IPipeline* pipeline)
{
  if (!artifact.paths.contains("rootDir"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing root folder");
  if (!artifact.paths.contains("rosFolder"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing ROS folder");
  if (!artifact.metadata.contains("packageName"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing package name");
  if (!artifact.metadata.contains("launchFile"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing launch file");

  const QString projectDir = artifact.paths["rootDir"].toString();
  const QString rosFolder = artifact.paths["rosFolder"].toString();
  const QString packageName = artifact.metadata["packageName"].toString();
  const QString launchFile = artifact.metadata["launchFile"].toString();

  if (rosFolder.isEmpty())
    return Result<maki::PipelineArtifact>::Failed("launchProject, empty build folder");
  if (projectDir.isEmpty())
    return Result<maki::PipelineArtifact>::Failed("launchProject, empty project folder");
  if (packageName.isEmpty())
    return Result<maki::PipelineArtifact>::Failed("launchProject, empty package name");
  if (launchFile.isEmpty())
    return Result<maki::PipelineArtifact>::Failed("launchProject, empty launch file name");

  const QString rosDistro = qEnvironmentVariable("ROS_DISTRO", "humble");
  const QString mapFile = optionalFile(settingValue(getSetting("mapFile"), maki::Value::createString("")));
  if (!mapFile.isEmpty() && !readableFile(mapFile))
    return Result<maki::PipelineArtifact>::Failed("launchProject, cannot read map YAML: {}", mapFile);

  const QString configuredModel = settingValue(getSetting("turtlebotModel"), maki::Value::createString("waffle_pi")).toString().trimmed();
  const QString turtlebotModel = configuredModel.isEmpty() ? QString("waffle_pi") : configuredModel;

  const QString gazeboModelPath = "/usr/share/gazebo-11/models:" + rosFolder + "/world/";
  const QString command = QString("source /opt/ros/%1/setup.bash && "
                                  "source install/setup.bash && "
                                  "export QT_QPA_PLATFORM=xcb && "
                                  "exec ros2 launch \"$1\" \"$2\" --noninteractive")
                            .arg(rosDistro);

  pipeline->startGroup("Launch ROS");

  auto* generate = new QProcess(this);

  // header:
  // stamp:
  // sec: 49663
  // nanosec: 47000000
  // frame_id: map
  // point:
  // x: 3.5312883853912354
  // y: -0.10825549066066742
  // z: 0.002471923828125
  // ---
  // header:
  // stamp:
  // sec: 49665
  // nanosec: 447000000
  // frame_id: map
  // point:
  // x: 2.407430410385132
  // y: 2.3800880908966064
  // z: 0.002471923828125
  // ---
  // header:
  // stamp:
  // sec: 49668
  // nanosec: 547000000
  // frame_id: map
  // point:
  // x: 1.5260671377182007
  // y: -1.3395830392837524
  // z: 0.002471923828125
  // ---
  // header:
  // stamp:
  // sec: 1987
  // nanosec: 147000000
  // frame_id: map
  // point:
  // x: 2.5276038646698
  // y: -0.008622930385172367
  // z: 0.004547119140625
  // ---
  // header:
  // stamp:
  // sec: 1993
  // nanosec: 947000000
  // frame_id: map
  // point:
  // x: 1.5498590469360352
  // y: 2.3427536487579346
  // z: 0.002471923828125
  // ---
  // header:
  // stamp:
  // sec: 1999
  // nanosec: 647000000
  // frame_id: map
  // point:
  // x: 3.732724189758301
  // y: 1.0060153007507324
  // z: 0.002471923828125
  // ---

#ifdef RUN_NATIVE

  generate->setWorkingDirectory(rosFolder);
  generate->setProgram("bash");

  generate->setArguments({
    "-c",
    command,
    "maki_ros",
    packageName,
    launchFile,
  });

  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("QT_X11_NO_MITSHM", "1");
  environment.insert("TURTLEBOT3_MODEL", turtlebotModel);
  // Read by the generated launch file; an empty value retains its original default.
  environment.insert("MAKI_ROS_MAP", mapFile);
  environment.insert("GAZEBO_MODEL_PATH", gazeboModelPath);

  generate->setProcessEnvironment(environment);
  generate->setProperty("abortSignal", SIGINT);
  generate->setProperty("abortTimeoutMs", 30000);

  pipeline->add(generate, maki::OnFail::STOP, nullptr, {"rviz", "Sensor origin", "frame does not exist"});
#else

  generate->setWorkingDirectory(projectDir);
  generate->setProgram("docker");

  // clang-format off
    QStringList dockerArguments{
      "run", "--rm", "--name", "maki_koda_runtime",
      "--init", "--sig-proxy=true", "--stop-signal=SIGINT", "--stop-timeout=15",
      "-u", "$(id -un)",
      "-e", "DISPLAY=" + qEnvironmentVariable("DISPLAY"),
      "-e", "QT_X11_NO_MITSHM=1",
      "-e", "TURTLEBOT3_MODEL=" + turtlebotModel,
      "-e", "GAZEBO_MODEL_PATH=" + gazeboModelPath,
      "--gpus", "all",
      "-e", "NVIDIA_DRIVER_CAPABILITIES=compute,utility,graphics,display",
      "-e", "__NV_PRIME_RENDER_OFFLOAD=1",
      "-e", "__GLX_VENDOR_LIBRARY_NAME=nvidia",
      "-v", "/tmp/.X11-unix:/tmp/.X11-unix:rw",
      "-v", rosFolder + ":" + rosFolder + ":rw",
      "-v", projectDir + ":" + rosFolder + "/src/koda_ros:rw",
      "-w", rosFolder,
    };
  // clang-format on

  // Keep the YAML next to its relative image file in the runtime container.
  // Mount only its directory, read-only, under a dedicated container path.
  if (!mapFile.isEmpty())
  {
    const QFileInfo info(mapFile);
    const QString containerDirectory = "/maki/mission-map";
    dockerArguments << "-v" << (info.absolutePath() + ":" + containerDirectory + ":ro") << "-e"
                    << ("MAKI_ROS_MAP=" + containerDirectory + "/" + info.fileName());
  }
  else
  {
    dockerArguments << "-e" << "MAKI_ROS_MAP=";
  }
  dockerArguments << "ros2:v1.0.0" << "bash" << "-ic" << command << "maki_ros" << packageName << launchFile;
  generate->setArguments(dockerArguments);

  pipeline->add(generate, maki::OnFail::EXECUTE,
                [this](int& exitCode, QProcess::ExitStatus& status) {
                  LOG_DEBUG("Stopping docker container");

                  auto* stop = new QProcess(this);
                  connect(stop, &QProcess::finished, stop, [this, stop](int code, QProcess::ExitStatus) {
                    stop->deleteLater();

                    if (code == 0)
                      return;

                    LOG_DEBUG("Failed to stop cleanly, killing docker container");

                    auto* kill = new QProcess(this);
                    connect(kill, &QProcess::finished, kill, &QObject::deleteLater);
                    kill->start("docker", {"kill", "maki_koda_runtime"});
                  });

                  stop->start("docker", {"stop", "-t", "5", "maki_koda_runtime"});
                },
                {"rviz", "Sensor origin", "frame does not exist"});

#endif

  pipeline->endGroup();

  return maki::PipelineArtifact{};
}

void ROSPlugin::buildSettings()
{
  mSettings.clear();

  auto add = [this](const QString& key, const QString& label, const QString& description, const koda::types::TypeReference& type,
                    const maki::Value& defaultValue, const RecordValue& metadata = {}) {
    maki::SettingField setting;
    setting.setKey(key);
    setting.setLabel(label);
    setting.setDescription(description);
    setting.setType(type);
    setting.setDefaultValue(defaultValue);
    setting.setMetadata(metadata);
    mSettings.push_back(setting);
  };

  maki::RecordValue mapFileMetadata;
  setRecordValue(mapFileMetadata, "fileFilter", maki::Value::createString("Map YAML (*.yaml *.yml)"));
  add("mapFile", "Map YAML",
      "Optional Nav2 map YAML. Used by RViz, Mission Point Capture and generated ROS launch files. "
      "Leave empty to use the live map/default generated map.",
      koda::types::TypeReference::createString(), maki::Value::createString(""), mapFileMetadata);

  maki::RecordValue rvizConfigMetadata;
  setRecordValue(rvizConfigMetadata, "fileFilter", maki::Value::createString("RViz configuration (*.rviz)"));
  add("rvizConfig", "RViz configuration",
      "Optional .rviz file for the standalone RViz tool. "
      "Mission Point Capture always uses its dedicated configuration.",
      koda::types::TypeReference::createString(), maki::Value::createString(""), rvizConfigMetadata);

  add("rvizUseSimTime", "RViz simulation time", "Use simulation time in the RViz tools. Leave disabled for offline map previews.",
      koda::types::TypeReference::createBool(), maki::Value::createBool(false));

  maki::RecordValue buildJobsMetadata;
  setRecordValue(buildJobsMetadata, "min", maki::Value::createInt(1));
  setRecordValue(buildJobsMetadata, "max", maki::Value::createInt(64));

  add("buildJobs", "Parallel build workers", "Number of parallel workers used by colcon build.", koda::types::TypeReference::createInt(),
      maki::Value::createInt(1), buildJobsMetadata);

  add("turtlebotModel", "TurtleBot3 model", "TURTLEBOT3_MODEL for launched ROS projects (burger, waffle or waffle_pi).",
      koda::types::TypeReference::createString(), maki::Value::createString("waffle_pi"));
}

VoidResult ROSPlugin::launchRviz()
{
  const QString mapFile = optionalFile(settingValue(getSetting("mapFile"), maki::Value::createString("")));
  QString configFile = optionalFile(settingValue(getSetting("rvizConfig"), maki::Value::createString("")));
  const bool useSimTime = settingValue(getSetting("rvizUseSimTime"), maki::Value::createBool(false)).toBool();

  if (!mapFile.isEmpty() && !readableFile(mapFile))
    return VoidResult::Failed("Cannot read map YAML: {}", mapFile);
  if (!configFile.isEmpty() && !readableFile(configFile))
    return VoidResult::Failed("Cannot read RViz configuration: {}", configFile);

  QFile session(":/maki/ros/ros_rviz_session.py");
  if (!session.open(QIODevice::ReadOnly))
    return VoidResult::Failed("Could not open the RViz session resource");

  auto* rviz = new QProcess(this);
  rviz->setObjectName("ros.rviz_session");

  // With a selected YAML but no custom RViz file, provide a Map display and
  // a top-down view. In ordinary RViz this does not register clicked points.
  if (!mapFile.isEmpty() && configFile.isEmpty())
  {
    QFile resource(":/maki/ros/mission_capture.rviz");
    if (!resource.open(QIODevice::ReadOnly))
    {
      delete rviz;
      return VoidResult::Failed("Could not open the default RViz configuration");
    }

    auto* config = new QTemporaryFile(QDir::tempPath() + "/maki_rviz_XXXXXX.rviz", rviz);
    const auto bytes = resource.readAll().replace("@CAPTURE_TOPIC@", "/clicked_point");
    if (!config->open() || config->write(bytes) != bytes.size() || !config->flush())
    {
      delete rviz;
      return VoidResult::Failed("Could not create the default RViz configuration");
    }
    configFile = config->fileName();
    config->close();  // removed automatically when the QProcess is deleted
  }

  const QString command = QStringLiteral("source \"/opt/ros/${ROS_DISTRO:-humble}/setup.bash\" >&2 && "
                                         "exec python3 -u -c \"$1\" \"${@:2}\"");
  rviz->setProgram("bash");
  rviz->setArguments({"-c", command, "maki_rviz", QString::fromUtf8(session.readAll()), "--map-file", mapFile, "--config", configFile, "--sim-time",
                      useSimTime ? "true" : "false"});

  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("TERM", "xterm-256color");
  environment.insert("CLICOLOR_FORCE", "1");
  environment.insert("QT_QPA_PLATFORM", "xcb");
  rviz->setProcessEnvironment(environment);
  connect(rviz, &QProcess::readyReadStandardOutput, rviz, [rviz] { rviz->readAllStandardOutput(); });
  connect(rviz, &QProcess::readyReadStandardError, rviz, [rviz] {
    const auto message = QString::fromUtf8(rviz->readAllStandardError()).trimmed();
    if (message.contains("RViz session:"))
      LOG_WARNING("RViz: {}", message);
    else if (!message.isEmpty())
      LOG_DEBUG("RViz: {}", message);
  });
  connect(rviz, &QProcess::finished, rviz, [rviz](int code, QProcess::ExitStatus status) {
    if (code != 0 || status != QProcess::NormalExit)
      LOG_WARNING("RViz session exited with code {}", code);
    rviz->deleteLater();
  });
  connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, rviz, [rviz] { stopRvizSession(rviz); });

  rviz->start();
  if (!rviz->waitForStarted())
  {
    const auto error = rviz->errorString();
    rviz->deleteLater();
    return VoidResult::Failed("Failed to start RViz: {}", error);
  }

  return VoidResult();
}

}  // namespace maki
