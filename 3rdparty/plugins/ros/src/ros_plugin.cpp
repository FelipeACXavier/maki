#include "ros_plugin.h"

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
    return Result<maki::PipelineArtifact>::Failed("buildProject, missing root folder");

  const QString projectDir = artifact.paths["rootDir"].toString();

  if (rosFolder.isEmpty())
    return Result<maki::PipelineArtifact>::Failed("buildProject, missing ros folder");

  LOG_DEBUG("Building ROS project in {} with ROS workspace: {}", projectDir, rosFolder);

#ifdef RUN_NATIVE
  const QString rosDistro = qEnvironmentVariable("ROS_DISTRO", "humble");
#else
  const QString rosDistro = "humble";
#endif

  const QString command = QString("source /opt/ros/%1/setup.bash && "
                                  "exec colcon build --symlink-install")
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

  return maki::PipelineArtifact{};
}

Result<maki::PipelineArtifact> ROSPlugin::launchRosProject(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const QString& rosFolder,
                                                           maki::IPipeline* pipeline)
{
  if (!artifact.paths.contains("rootDir"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing root folder");

  if (!artifact.metadata.contains("packageName"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing package name");

  if (!artifact.metadata.contains("launchFile"))
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing launch file");

  if (rosFolder.isEmpty())
    return Result<maki::PipelineArtifact>::Failed("launchProject, missing ros folder");

  const QString projectDir = artifact.paths["rootDir"].toString();
  const QString packageName = artifact.metadata["packageName"].toString();
  const QString launchFile = artifact.metadata["launchFile"].toString();

#ifdef RUN_NATIVE
  const QString rosDistro = qEnvironmentVariable("ROS_DISTRO", "humble");
#else
  const QString rosDistro = "humble";
#endif

  const QString gazeboModelPath = "/usr/share/gazebo-11/models:" + rosFolder + "/world/";
  const QString command = QString("source /opt/ros/%1/setup.bash && "
                                  "source install/setup.bash && "
                                  "exec ros2 launch \"$1\" \"$2\"")
                            .arg(rosDistro);

  pipeline->startGroup("Launch ROS");

  auto* generate = new QProcess(this);

#ifdef RUN_NATIVE

  generate->setWorkingDirectory(rosFolder);
  generate->setProgram("bash");

  generate->setArguments({
    "-ic",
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
  pipeline->add(generate, maki::OnFail::STOP);
#else

  generate->setWorkingDirectory(projectDir);
  generate->setProgram("docker");

  // clang-format off
  generate->setArguments({
    "run", "--rm", "--name", "maki_koda_runtime",
    "-u", "felaze",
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

}  // namespace maki
