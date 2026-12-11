#include "ros_plugin.h"

#include <QCoreApplication>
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
#include "pipeline_artifact.h"
#include "result.h"
#include "string_helpers.h"
#include "tools/ros_graph_widget.h"
#include "tools/ros_parameter_widget.h"
#include "types.h"
#include "typing/type_registry.h"

namespace maki
{
bool ROSPlugin::setup()
{
  return true;
}

bool ROSPlugin::tearDown()
{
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

  if (auto ui = mServices->ui())
  {
    QList<maki::Tool> tools{
      maki::Tool{.id = "ros.parameters",
                 .name = "Runtime Parameters",
                 .description = "Inspect and change live ROS 2 node parameters",
                 .implementation =
                   maki::Tool::InternalTool{
                     [](QWidget* parent = nullptr) -> QWidget* {
#ifdef RUN_NATIVE
                       return new RosParameterWidget(true, parent);
#else
                       return new RosParameterWidget(false, parent);
#endif
                     },
                   }},
      maki::Tool{.id = "ros.graph",
                 .name = "ROS Graph Explorer",
                 .description = "Inspect running ROS nodes, topics, services and actions",
                 .implementation =
                   maki::Tool::InternalTool{
                     [](QWidget* parent = nullptr) -> QWidget* {
#ifdef RUN_NATIVE
                       return new RosGraphWidget(true, parent);
#else
                       return new RosGraphWidget(false, parent);
#endif
                     },
                   }},
    };
#ifdef RUN_NATIVE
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
  const QString command = QString("source /opt/ros/%1/setup.bash && "
                                  "exec colcon build --symlink-install --parallel-workers 4")
                            .arg(rosDistro);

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
  const QString gazeboModelPath = "/usr/share/gazebo-11/models:" + rosFolder + "/world/";
  const QString command = QString("source /opt/ros/%1/setup.bash && "
                                  "source install/setup.bash && "
                                  "export QT_QPA_PLATFORM=xcb && "
                                  "exec ros2 launch \"$1\" \"$2\" --noninteractive")
                            // "grep --line-buffered -v \"Sensor origin\" | "
                            // "grep --line-buffered -v rviz | "
                            // "grep --line-buffered -v \"frame does not exist\"")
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
  environment.insert("TURTLEBOT3_MODEL", "waffle_pi");
  environment.insert("GAZEBO_MODEL_PATH", gazeboModelPath);

  generate->setProcessEnvironment(environment);
  generate->setProperty("abortSignal", SIGINT);
  generate->setProperty("abortTimeoutMs", 30000);

  pipeline->add(generate, maki::OnFail::STOP);
#else

  generate->setWorkingDirectory(projectDir);
  generate->setProgram("docker");

  // clang-format off
    generate->setArguments({
      "run", "--rm", "--name", "maki_koda_runtime",
      "--init", "--sig-proxy=true", "--stop-signal=SIGINT", "--stop-timeout=15",
      "-u", "$(id -un)",
                           "-e", "DISPLAY=" + qEnvironmentVariable("DISPLAY"),
                           "-e", "QT_X11_NO_MITSHM=1",
                           "-e", "TURTLEBOT3_MODEL=waffle_pi",
                           "-e", "GAZEBO_MODEL_PATH=" + gazeboModelPath,
                           "--gpus", "all",
                           "-e", "NVIDIA_DRIVER_CAPABILITIES=compute,utility,graphics,display",
                           "-e", "__NV_PRIME_RENDER_OFFLOAD=1",
                           "-e", "__GLX_VENDOR_LIBRARY_NAME=nvidia",
                           "-v", "/tmp/.X11-unix:/tmp/.X11-unix:rw",
                           "-v", rosFolder + ":" + rosFolder + ":rw",
                           "-v", projectDir + ":" + rosFolder + "/src/koda_ros:rw",
                           "-w", rosFolder,
                           "ros2:v1.0.0",
                           "bash", "-ic", command,
                           "maki_ros",
                           packageName,
                           launchFile,
    });
  // clang-format on

  pipeline->add(generate, maki::OnFail::EXECUTE, [this](int& exitCode, QProcess::ExitStatus& status) {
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
  });

#endif

  pipeline->endGroup();

  return maki::PipelineArtifact{};
}

void ROSPlugin::buildSettings()
{
}

VoidResult ROSPlugin::launchRviz()
{
  const QString rosDistro = qEnvironmentVariable("ROS_DISTRO", "humble");
  const QString command = QString("source /opt/ros/%1/setup.bash && "
                                  "export QT_QPA_PLATFORM=xcb && "
                                  "exec rviz2")
                            .arg(rosDistro);

  LOG_DEBUG("Launching: {}", command);
  auto* rviz = new QProcess(this);
  rviz->setProgram("bash");
  rviz->setArguments({"-ic", command});

  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("TERM", "xterm-256color");
  environment.insert("CLICOLOR_FORCE", "1");
  rviz->setProcessEnvironment(environment);
  connect(rviz, &QProcess::finished, rviz, &QObject::deleteLater);
  connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, rviz, [rviz] {
    if (rviz->state() == QProcess::NotRunning)
      return;

    rviz->terminate();
    if (!rviz->waitForFinished(2000))
    {
      rviz->kill();
      rviz->waitForFinished(1000);
    }
  });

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
