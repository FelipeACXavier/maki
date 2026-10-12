#include "koda_generator.h"

#include <qdir.h>
#include <qprocess.h>

#include <QApplication>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QProcess>
#include <QTextStream>
#include <QTimer>
#include <algorithm>

#include "actions/cpp_action.h"
#include "actions/dezyne_action.h"
#include "actions/koda_action.h"
#include "actions/ros_build.h"
#include "actions/ros_copy.h"
#include "actions/ros_launch.h"
#include "actions/simulate_action.h"
#include "actions/verify_action.h"
#include "ast/koda_compiler.h"
#include "control_widget.h"
#include "dzn_client/dezyne_simulator.h"
#include "dzn_client/simulation_scene.h"
#include "idocument.h"
#include "ilogging.h"
#include "ipipeline.h"
#include "isettings.h"
#include "iui.h"
#include "logging.h"
#include "maki_to_koda.h"
#include "pipeline_artifact.h"
#include "result.h"
#include "string_helpers.h"
#include "svg_tool_button.h"
#include "types.h"
#include "typing/type_registry.h"

static const QString ACCEPT_TEXT = "Accept";
static const QString REJECT_TEXT = "Reject";

bool KodaGenerator::setup()
{
  if (!mSimulator)
  {
    mSimulator = new DezyneSimulator(this);

    connect(mSimulator, &DezyneSimulator::simulationStarted, this, &KodaGenerator::simulationStarted);
    connect(mSimulator, &DezyneSimulator::simulationUpdated, this, &KodaGenerator::simulationUpdated);
  }

  if (!mTraceMap)
    mTraceMap = std::make_shared<koda::TraceabilityMap>();

  // Start the ide daemon on a specific port
  return startDaemon();
}

bool KodaGenerator::tearDown()
{
  if (auto* tab = mServices->ui())
    tab->deregisterPlugin(languageName());

  return stopDaemon();
}

void KodaGenerator::buildSettings()
{
  // -d, --debug             enable debug ouput
  // -b, --view-port=PORT    browser view listen PORT [3002]
  // -e, --editor-port=PORT  editor listen PORT [3003]
  // -h, --help              display this help and exit
  // -i, --ide-port=PORT     ide command listen PORT [3001]
  // -l, --log-file=LOG      write output to LOG
  // -v, --verbose           be more verbose, show progress
  // -w, --http-port=PORT    web server http listen PORT [3000]

  maki::SettingField httpPort;
  httpPort.setKey("httpPort");
  httpPort.setLabel("HTTP Port");
  httpPort.setDescription("Web server HTTP port");
  httpPort.setDefaultValue(3000);

  QVariantMap httpMetadata;
  httpMetadata["min"] = 3000;
  httpMetadata["max"] = 4000;
  httpPort.setMetadata(httpMetadata);

  httpPort.setType(Types::PropertyTypes::INTEGER);
  mSettings.push_back(httpPort);

  maki::SettingField idePort;
  idePort.setKey("idePort");
  idePort.setLabel("IDE Port");
  idePort.setDescription("IDE command listen port");
  idePort.setDefaultValue(3001);
  idePort.setType(Types::PropertyTypes::INTEGER);
  mSettings.push_back(idePort);

  maki::SettingField viewPort;
  viewPort.setKey("viewPort");
  viewPort.setLabel("View Port");
  viewPort.setDescription("Browser view listen port");
  viewPort.setDefaultValue(3002);
  viewPort.setType(Types::PropertyTypes::INTEGER);
  mSettings.push_back(viewPort);

  maki::SettingField editorPort;
  editorPort.setKey("editorPort");
  editorPort.setLabel("Editor Port");
  editorPort.setDescription("Editor listen port");
  editorPort.setDefaultValue(3003);
  editorPort.setType(Types::PropertyTypes::INTEGER);
  mSettings.push_back(editorPort);

  maki::SettingField debug;
  debug.setKey("debug");
  debug.setLabel("Debug");
  debug.setDescription("Enable debug output");
  debug.setDefaultValue(false);
  debug.setType(Types::PropertyTypes::BOOLEAN);
  mSettings.push_back(debug);

  maki::SettingField verbose;
  verbose.setKey("verbose");
  verbose.setLabel("Verbose");
  verbose.setDescription("Be more verbose, show progress");
  verbose.setDefaultValue(false);
  verbose.setType(Types::PropertyTypes::BOOLEAN);
  mSettings.push_back(verbose);

  maki::SettingField taskOnly;
  taskOnly.setKey("taskOnly");
  taskOnly.setLabel("Task only");
  taskOnly.setDescription("Only verify the top level task");
  taskOnly.setDefaultValue(false);
  taskOnly.setType(Types::PropertyTypes::BOOLEAN);
  mSettings.push_back(taskOnly);

  maki::SettingField validateOnSave;
  validateOnSave.setKey("validateOnSave");
  validateOnSave.setLabel("Validate on save");
  validateOnSave.setDescription("Validate the system on every save");
  validateOnSave.setDefaultValue(false);
  validateOnSave.setType(Types::PropertyTypes::BOOLEAN);
  mSettings.push_back(validateOnSave);

  maki::SettingField focusOnSimulation;
  focusOnSimulation.setKey("focusOnSimulation");
  focusOnSimulation.setLabel("Simulate with MAKI blocks");
  focusOnSimulation.setDescription("If set, the simulator will focus on the MAKI blocks instead of the sequence diagram");
  focusOnSimulation.setDefaultValue(true);
  focusOnSimulation.setType(Types::PropertyTypes::BOOLEAN);
  mSettings.push_back(focusOnSimulation);
}

void KodaGenerator::settingsChanged(const QVector<maki::SettingField>& settings)
{
  for (auto& setting : mSettings)
  {
    for (const auto& incoming : settings)
    {
      if (setting.getKey() != incoming.getKey())
        continue;

      setting.setValue(incoming.getValue());
    }
  }
}

void KodaGenerator::setHostServices(maki::IHostServices* services)
{
  mServices = services;

  if (auto logger = mServices->logger())
  {
    logging::gSourceName = languageName().toStdString();
    logging::gSilentLog = false;
    logger->registerPlugin(languageName(), logging::gLogToStream);
  }

  buildSettings();

  // Setup settings
  if (auto service = mServices->settings())
  {
    service->registerSettings(languageName(), version(), manifest().iconPath(), mSettings);

    auto settings = service->getPluginSettings(languageName());
    if (!settings.isEmpty())
      mSettings = settings;
  }

  if (auto pluginTab = mServices->ui())
    pluginTab->registerPlugin(languageName(), [this](QGraphicsScene* scene) { return createSimulationScene(scene, mLastUpdate); });
}

void KodaGenerator::setAssetDir(const QDir& dir)
{
  mAssetDir = dir;
}

QList<std::shared_ptr<maki::IPipelineAction>> KodaGenerator::pipelineActions()
{
  return {
      std::make_shared<GenerateKodaAction>(this), std::make_shared<GenerateDezyneAction>(this), std::make_shared<GenerateCppAction>(this),
      std::make_shared<KodaVerifyAction>(this),   std::make_shared<KodaSimulateAction>(this),   std::make_shared<KodaRosCopySources>(),
      std::make_shared<KodaRosBuild>(this),       std::make_shared<KodaRosLaunch>(this),
  };
}

void KodaGenerator::publishErrors(const std::vector<koda::Error>& errors) const
{
  if (!errors.empty())
  {
    auto firstError = errors.front();
    if (mServices)
      mServices->errorOnNode(QString::fromStdString(firstError.nodeId), QString::fromStdString(firstError.flowId), QString::fromStdString(firstError.message));
  }
}

Result<maki::PipelineArtifact> KodaGenerator::generateKoda(const maki::PipelineArtifact& artifact, const QDir& outputFolder)
{
  mOutputFolder = outputFolder;
  if (!mOutputFolder.exists())
    mOutputFolder.mkdir(".");

  LOG_DEBUG("Generating Koda files with {} nodes", mServices->document()->getnodes().size());
  QString code = "";

  // Clean before generation
  if (mTraceMap)
    mTraceMap->clear();

  const auto* typeRegistry = mServices->document()->getTypesRegistry();
  koda::MakiToKoda makiToKoda(typeRegistry, mTraceMap);
  const auto missionParameters = mServices->document()->getparameters();
  auto generated = makiToKoda.generate(mServices->document()->getnodes(), missionParameters);
  publishErrors(makiToKoda.getErrors());
  if (!generated)
    return Result<maki::PipelineArtifact>::Failed(generated.ErrorMessage());

  mAST = std::make_shared<koda::System>(makiToKoda.getAST());

  QString fileName = mOutputFolder.filePath("task.kd");
  QFile file(fileName);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return Result<maki::PipelineArtifact>::Failed("Failed to open device for writing: " + fileName.toStdString());

  QTextStream out(&file);
  out << generated.Value();
  file.close();

  LOG_DEBUG("Created file: {}", fileName);

  maki::PipelineArtifact output;
  output.metadata = {
      {"sources", {fileName}},
  };

  return output;
}

Result<maki::PipelineArtifact> KodaGenerator::generateDezyne(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const maki::ValueMap& parameters,
                                                             maki::IPipeline* pipeline)
{
  if (!artifact.metadata.contains("sources"))
    return Result<maki::PipelineArtifact>::Failed("generateDezyne, missing input sources");

  const QStringList inputFiles = artifact.metadata["sources"].toStringList();
  if (!outputFolder.exists())
    outputFolder.mkpath(".");

  // Make sure the output is clean before the generation
  auto modelsOutputFolder = QDir(outputFolder.absolutePath() + "/models");
  auto libOutputFolder = QDir(outputFolder.absolutePath() + "/models/lib");
  if (modelsOutputFolder.exists())
    modelsOutputFolder.removeRecursively();

  modelsOutputFolder.mkpath(".");

  koda::Compiler compiler;
  for (const auto& file : inputFiles)
  {
    koda::CompilerOptions options;
    if (parameters.contains("Simulate"))
      options.simulation = parameters.at("Simulate").toBool();
    if (parameters.contains("Start wait"))
      options.startWait = parameters.at("Start wait").toDouble();
    if (parameters.contains("Verbose"))
      options.verbose = 1;

    if (mAST && !(parameters.contains("From file") && parameters.at("From file").toBool()))
    {
      options.ast = mAST;
      options.typeRegistry = std::make_shared<koda::types::TypeRegistry>(*mServices->document()->getTypesRegistry());
    }
    options.emitters.push_back("dezyne");

    options.traceability = mTraceMap;
    options.inputFile = file.toStdString();
    options.outputDir = modelsOutputFolder.absolutePath().toStdString();
    LOG_DEBUG("Generating from file: {} to {}", file, outputFolder.absolutePath());
    RETURN_ON_FAILURE_AS(compiler.parse(options), maki::PipelineArtifact);
    RETURN_ON_FAILURE_AS(compiler.generate(), maki::PipelineArtifact);
  }

  QStringList includeFolders = {};
  includeFolders << modelsOutputFolder.absolutePath();
  includeFolders << libOutputFolder.absolutePath();

  // Finally, set the files to be verified
  // We don't need to verify the library files
  QStringList filters;
  filters << "*.dzn";

  QStringList outputFiles = {};
  for (const auto& file : modelsOutputFolder.entryList(filters, QDir::Files))
    outputFiles << modelsOutputFolder.absoluteFilePath(file);

  for (const auto& file : libOutputFolder.entryList(filters, QDir::Files))
    outputFiles << libOutputFolder.absoluteFilePath(file);

  maki::PipelineArtifact output;
  output.paths = {
      {"modelDir", modelsOutputFolder.absolutePath()},
  };
  output.metadata = {
      {"sources", outputFiles},
      {"includes", includeFolders},
  };

  mDezyneOutputFolder = modelsOutputFolder;

  if (mTraceMap)
    mTraceMap->print();

  return output;
}

Result<maki::PipelineArtifact> KodaGenerator::generateCpp(const maki::PipelineArtifact& artifact, const QDir& outputFolder, maki::IPipeline* pipeline)
{
  if (!artifact.metadata.contains("sources"))
    return Result<maki::PipelineArtifact>::Failed("generateCpp, missing input sources");
  else if (!artifact.metadata.contains("includes"))
    return Result<maki::PipelineArtifact>::Failed("Missing input includes");

  const QStringList inputFiles = artifact.metadata["sources"].toStringList();
  const QStringList includeFolders = artifact.metadata["includes"].toStringList();
  if (!outputFolder.exists())
    outputFolder.mkpath(".");

  auto cppOutputFolder = QDir(outputFolder.absolutePath() + "/cpp");
  if (cppOutputFolder.exists())
    cppOutputFolder.removeRecursively();

  cppOutputFolder.mkpath(".");

  QStringList outputSourceFiles = {};
  QStringList outputHeaderFiles = {};

  pipeline->startGroup("CppGeneration");
  for (const auto& f : inputFiles)
  {
    auto fullPath = cppOutputFolder.absoluteFilePath(f);
    LOG_INFO("Will generate file: {}", fullPath);
    const QString command = "dzn";
    QStringList arguments = {
        "code", "-l", "c++", "-o", cppOutputFolder.absolutePath(), fullPath,
    };

    if (fullPath.contains("_task"))
    {
      QString name = QFileInfo(fullPath).completeBaseName();
      arguments << "-s" << "c" + name.replace("_task", "");
    }

    for (const auto& inc : includeFolders)
      arguments << "-I" << inc;

    QProcess* generate = new QProcess(this);
    generate->setProgram(command);
    generate->setArguments(arguments);

    QFileInfo info(fullPath);
    QString baseName = info.baseName();
    outputHeaderFiles << cppOutputFolder.absolutePath() + "/" + baseName + ".hh";
    outputSourceFiles << cppOutputFolder.absolutePath() + "/" + baseName + ".cc";

    pipeline->add(generate, maki::OnFail::STOP);
  }
  pipeline->endGroup();

  // Add dzn lib includes as well
  LOG_DEBUG("Using asset dir: {}", mAssetDir->absolutePath());
  maki::PipelineArtifact output;
  output.paths = {
      {"includeDir", mAssetDir->absoluteFilePath("dzn_files/include")},
      {"sourceDir", {mAssetDir->absoluteFilePath("dzn_files/src")}},
  };
  output.metadata = {
      {"sources", outputSourceFiles},
      {"includes", outputHeaderFiles},
  };

  return output;
}

VoidResult KodaGenerator::verify(const maki::PipelineArtifact& artifact, const QDir& outputFolder, maki::IPipeline* pipeline)
{
  LOG_INFO("Running verification");

  if (!artifact.metadata.contains("sources"))
    return Result<maki::PipelineArtifact>::Failed("verify, missing input sources");
  else if (!artifact.metadata.contains("includes"))
    return Result<maki::PipelineArtifact>::Failed("verify, missing input includes");
  else if (mServices == nullptr)
    return VoidResult::Failed("Cannot proceed with verification, no services provided");
  else if (pipeline == nullptr)
    return VoidResult::Failed("Cannot proceed with verification, no pipeline provided");
  else if (mServices->document() == nullptr)
    return VoidResult::Failed("Cannot proceed with verification, no document provided");

  if (mServices->document()->getnodes().isEmpty())
    return VoidResult::Failed("Nothing to verify");

  if (!setup())
    return VoidResult::Failed("Failed to setup the daemon");

  const QStringList inputFiles = artifact.metadata["sources"].toStringList();
  const QStringList includeFolders = artifact.metadata["includes"].toStringList();

  auto taskOnly = getSetting("taskOnly");
  pipeline->startGroup("Verification");
  for (const QString& f : inputFiles)
  {
    if (f.contains("/a_") || f.contains("types"))
      continue;
    if (f.contains("arbiter") || f.contains("/lib/"))
      continue;
    if (taskOnly.getValue().isValid() && taskOnly.getValue().toBool() && !f.contains("_task"))
      continue;

    LOG_DEBUG("Will verify file: {}", f);
    const QString command = "ide";
    QStringList arguments = {"verify", f};
    for (const auto& inc : includeFolders)
      arguments << "-I" << inc;

    QProcess* generate = new QProcess(this);
    generate->setProgram(command);
    generate->setArguments(arguments);

    pipeline->add(generate, maki::OnFail::STOP);
  }
  pipeline->endGroup();

  return VoidResult();
}

VoidResult KodaGenerator::simulate(const maki::PipelineArtifact& artifact)
{
  LOG_INFO("Running simulation");

  if (mServices == nullptr)
    return VoidResult::Failed("Cannot proceed with simulation, no services provided");
  else if (mServices->ui() == nullptr)
    return VoidResult::Failed("Cannot proceed with simulation, no plugin tab provided");
  else if (mServices->document() == nullptr)
    return VoidResult::Failed("Cannot proceed with simulation, no document provided");

  if (!artifact.paths.contains("modelDir"))
    return VoidResult::Failed("No model folder provided");
  if (!artifact.metadata.contains("sources"))
    return VoidResult::Failed("No sources provided");
  if (!artifact.metadata.contains("includes"))
    return VoidResult::Failed("No includes provided");

  if (!setup())
    return VoidResult::Failed("Failed to setup the daemon");

  const auto modelsFolder = artifact.paths["modelDir"].toString();
  const auto sourceFiles = artifact.metadata["sources"].toStringList();
  const auto includeFolders = artifact.metadata["includes"].toStringList();

  for (const QString& file : sourceFiles)
  {
    if (!file.contains("_task"))
      continue;

    LOG_INFO("Will simulate: {}", file);

    mSimulator->setWorkingDirectory(modelsFolder);
    mSimulator->setSimulationModel(file);
    mSimulator->setSimulationIncludes(includeFolders);
    return mSimulator->startSimulation(QUuid::createUuid().toString());
  }

  return VoidResult();
}

Result<maki::PipelineArtifact> KodaGenerator::buildRosProject(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const QString& rosFolder,
                                                              maki::IPipeline* pipeline)
{
  if (!artifact.paths.contains("rootDir"))
    return Result<maki::PipelineArtifact>::Failed("buildProject, missing root folder");

  const QString projectDir = artifact.paths["rootDir"].toString();
  if (rosFolder.isEmpty())
    return Result<maki::PipelineArtifact>::Failed("buildProject, missing ros folder");

  LOG_DEBUG("Building ROS project in {} with ROS workspace: {}", projectDir, rosFolder);
  pipeline->startGroup("Build ROS");
  QProcess* generate = new QProcess(this);
  generate->setWorkingDirectory(projectDir);
  generate->setProgram("docker");
  // clang-format off
  QStringList args = {
      "run",
      "--rm",
      "-u", "felaze",
      "-e", "TERM=xterm-256color",
      "-e", "CLICOLOR_FORCE=1",
      "-v", rosFolder + ":" + rosFolder,
      "-v", projectDir + ":" + rosFolder + "/src/koda_ros",
      "-w", rosFolder,
      "ros2:v1.0.0",
      "bash", "-ic", "source /opt/ros/humble/setup.bash && colcon build --symlink-install",
  };
  // clang-format on
  generate->setArguments(args);

  pipeline->add(generate, maki::OnFail::STOP);
  pipeline->endGroup();

  return maki::PipelineArtifact{};
}

Result<maki::PipelineArtifact> KodaGenerator::launchRosProject(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const QString& rosFolder,
                                                               maki::IPipeline* pipeline)
{
  if (!artifact.paths.contains("rootDir"))
    return Result<maki::PipelineArtifact>::Failed("buildProject, missing root folder");
  if (!artifact.metadata.contains("packageName"))
    return Result<maki::PipelineArtifact>::Failed("buildProject, missing package name");
  if (!artifact.metadata.contains("launchFile"))
    return Result<maki::PipelineArtifact>::Failed("buildProject, missing launch file");

  const QString projectDir = artifact.paths["rootDir"].toString();
  const QString packageName = artifact.metadata["packageName"].toString();
  const QString launchFile = artifact.metadata["launchFile"].toString();

  pipeline->startGroup("Launch ROS");
  QProcess* generate = new QProcess(this);
  generate->setWorkingDirectory(projectDir);
  generate->setProgram("docker");
  // clang-format off
  QStringList args = {
    "run",
    "--rm",
    "--name", "maki_koda_runtime",
    "-u", "felaze",
    "-e", "DISPLAY=" + qEnvironmentVariable("DISPLAY"),
    "-e", "QT_X11_NO_MITSHM=1",
    "-e", "TURTLEBOT3_MODEL=waffle_pi",
    "-e", "GAZEBO_MODEL_PATH=/usr/share/gazebo-11/models:/home/felaze/ros2_ws/world/",
    "--device", "/dev/dri/card1:/dev/dri/card1",
    "--device", "/dev/dri/renderD128:/dev/dri/renderD128",
    "-v", "/tmp/.X11-unix:/tmp/.X11-unix:rw",
    "-v", "/home/felaze/ros2_ws:/home/felaze/ros2_ws:rw",
    "-v", projectDir + ":/home/felaze/ros2_ws/src/koda_ros:rw",
    "-w", "/home/felaze/ros2_ws",
    "ros2:v1.0.0",
    "bash", "-ic", QString("source /opt/ros/humble/setup.bash && source install/setup.bash && ros2 launch %1 %2 2>&1 | grep --line-buffered -v \"Sensor origin\" | grep --line-buffered -v rviz | grep --line-buffered -v \"frame does not exist\"").arg(packageName, launchFile),
  };
  // clang-format on
  generate->setArguments(args);

  pipeline->add(generate, maki::OnFail::EXECUTE, [this](int& exitCode, QProcess::ExitStatus& status) {
    LOG_DEBUG("Stopping docker container");

    auto* stop = new QProcess(this);
    connect(stop, &QProcess::finished, this, [this, stop, &exitCode, &status](int code, QProcess::ExitStatus) {
      stop->deleteLater();
      if (code == 0)
      {
        exitCode = 0;
        status = QProcess::NormalExit;
        return;
      }

      LOG_DEBUG("Failed to stop cleanly, killing docker container");
      auto* kill = new QProcess(this);
      connect(kill, &QProcess::finished, this, [kill, &exitCode, &status](int code, QProcess::ExitStatus) {
        exitCode = code;
        if (code == 0)
          status = QProcess::NormalExit;

        kill->deleteLater();
      });
      kill->start("docker", {"kill", "maki_koda_runtime"});
    });
    stop->start("docker", {"stop", "-t", "5", "maki_koda_runtime"});
  });
  pipeline->endGroup();

  return maki::PipelineArtifact{};
}

bool KodaGenerator::startDaemon()
{
  if (mDaemon && mDaemon->state() != QProcess::ProcessState::NotRunning)
    return true;

  LOG_DEBUG("Setting up daemon");
  stopDaemon();

  mDaemon = new QProcess(this);
  connect(mDaemon, &QProcess::started, this, []() { LOG_DEBUG("Process started"); });
  connect(mDaemon, &QProcess::readyReadStandardOutput, this, [this]() { LOG_DEBUG("{}", mDaemon->readAllStandardOutput().trimmed().toStdString()); });
  connect(mDaemon, &QProcess::readyReadStandardError, this, [this]() { LOG_DEBUG("{}", mDaemon->readAllStandardError().trimmed().toStdString()); });
  connect(mDaemon, &QProcess::finished, this,
          [](int exitCode, QProcess::ExitStatus status) { LOG_DEBUG("Daemon finished with code {} and status {}", exitCode, (int)status); });

  // Non-blocking start
  QStringList arguments = {"daemon"};
  auto debug = getSetting("debug");
  if (debug.getValue().isValid() && debug.getValue().toBool())
    arguments.push_back("--debug");

  mDaemon->setProgram("ide");
  mDaemon->setArguments(arguments);
  mDaemon->start();

  return mDaemon->waitForStarted();
}

bool KodaGenerator::stopDaemon()
{
  if (!mDaemon)
    return true;

  bool terminate = true;
  if (mDaemon->state() != QProcess::NotRunning)
  {
    mDaemon->terminate();
    terminate = mDaemon->waitForFinished(2500);
    if (!terminate)
    {
      mDaemon->kill();
      terminate = mDaemon->waitForFinished();
    }
  }

  mDaemon = nullptr;
  return terminate;
}

void KodaGenerator::simulationStarted()
{
  if (!mServices)
    return;

  // mSimulator->triggerEvent("api.trigger");

  if (auto pluginTab = mServices->ui())
  {
    LOG_INFO("Simulation started");
    pluginTab->openScene(languageName());
  }
}

maki::SettingField KodaGenerator::getSetting(const QString& key) const
{
  for (const auto& s : mSettings)
    if (s.getKey() == key)
      return s;

  return maki::SettingField();
}

void KodaGenerator::simulationUpdated(const QJsonObject& obj)
{
  LOG_DEBUG("Simulation updated");
  mLastUpdate = obj;
  mServices->ui()->updateScene(languageName());
}

VoidResult KodaGenerator::createSimulationScene(QGraphicsScene* scene, const QJsonObject& obj)
{
  // Nothing to render
  if (obj.isEmpty())
    return VoidResult();

  // auto pretty = QJsonDocument(obj).toJson(QJsonDocument::Indented);
  // LOG_DEBUG("Received message: {}", pretty.toStdString());

  auto currentTheme = mServices->ui()->currentTheme();
  if (!mTraceBuilder)
    mTraceBuilder = std::make_unique<TraceSceneBuilder>(currentTheme, TraceSceneBuilder::Style{});

  auto clickHandler = [this](const QString& instance, const QString& labelText, bool illegal) {
    LOG_DEBUG("Sending data: {} {}", instance, labelText);
    mSimulator->triggerEvent(labelText);
  };

  QString err;
  if (!mTraceBuilder->buildScene(obj, scene, clickHandler, &err))
    return VoidResult::Failed("Failed to build scene: " + err.toStdString());

  // auto focus = getSetting("focusOnSimulation");
  // if (focus.getType() == Types::PropertyTypes::BOOLEAN && focus.getValue().toBool())
  //   highlightActiveNode(obj, scene, currentTheme);

  return VoidResult();
};

void KodaGenerator::highlightActiveNode(const QJsonObject& json, QGraphicsScene* currentScene, const maki::Theme& theme)
{
  if (!mServices)
    return;

  if (!mTraceMap)
    return;

  QString lastEvent;
  if (json.contains("trail") && json["trail"].isArray() && !json["trail"].toArray().isEmpty())
  {
    auto emitterEvent = json["trail"].toArray().last().toString();
    auto makiEvent = mTraceMap->eventForEmitterEvent(emitterEvent.toStdString());
    if (makiEvent)
      lastEvent = QString::fromStdString(makiEvent.value());
  }

  auto candidates = collectCandidates(json);
  for (auto& candidate : candidates)
  {
    LOG_DEBUG("Trying to find node of candidate: {}", candidate.instance);
    auto* container = new maki::ControlWidget();
    container->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    auto* containerLayout = new QVBoxLayout(container);
    containerLayout->setContentsMargins(theme.spacing, 4, theme.spacing, 4);
    containerLayout->setSpacing(4);

    auto* controlsContainer = new QWidget(container);
    auto* controlsLayout = new QHBoxLayout(controlsContainer);
    controlsLayout->setContentsMargins(4, 4, 4, 4);
    controlsLayout->setAlignment(Qt::AlignCenter);
    controlsLayout->setSpacing(4);

    QColor highlight;
    bool isFirst = true;
    bool requiresAbort = true;
    int maxLabelWidth = 0;
    QFontMetrics fm(controlsContainer->font());
    for (const auto& label : candidate.labels)
    {
      auto config = getConfigFromCandidate(candidate, label, theme);
      if (!config)
        continue;

      maxLabelWidth = std::max(maxLabelWidth, fm.horizontalAdvance(config->text));
    }

    // Make sure the labels are ordered
    std::stable_sort(candidate.labels.begin(), candidate.labels.end(), [&](const QString& a, const QString& b) {
      const auto ca = getConfigFromCandidate(candidate, a, theme);
      const auto cb = getConfigFromCandidate(candidate, b, theme);

      if (!ca || !cb)
        return false;

      return ca->text == ACCEPT_TEXT && cb->text != ACCEPT_TEXT;
    });

    for (const auto& label : candidate.labels)
    {
      auto palette = currentScene->palette();
      auto config = getConfigFromCandidate(candidate, label, theme);
      if (!config)
        continue;

      if (!isFirst)
      {
        auto* line = new QFrame(controlsContainer);
        line->setFrameShape(QFrame::VLine);
        controlsLayout->addWidget(line);
      }

      controlsLayout->addWidget(createControl(config->text, config->iconPath, label, maxLabelWidth, controlsContainer), 1);

      if (config->highlightColor.isValid())
        highlight = config->highlightColor;
      if (!config->requiresAbort)
        requiresAbort = config->requiresAbort;

      isFirst = false;
    }

    if (!candidate.instanceState.isEmpty())
    {
      auto stateLabel = new QLabel(tr("State") + ": " + candidate.instanceState, container);
      stateLabel->setAlignment(Qt::AlignLeft);
      containerLayout->addWidget(stateLabel);
    }

    if (!lastEvent.isEmpty())
    {
      auto eventLabel = new QLabel(tr("Event") + ": " + lastEvent, container);
      eventLabel->setAlignment(Qt::AlignLeft);
      containerLayout->addWidget(eventLabel);
    }

    if (!candidate.instanceState.isEmpty() || !lastEvent.isEmpty())
    {
      auto* line = new QFrame(container);
      line->setFrameShape(QFrame::HLine);
      containerLayout->addWidget(line);
    }

    if (requiresAbort)
    {
      if (controlsLayout->count() > 0)
      {
        auto* line = new QFrame(controlsContainer);
        line->setFrameShape(QFrame::VLine);
        controlsLayout->addWidget(line);
      }

      controlsLayout->addWidget(createControl("Abort", ":/icons/abort.svg", "api.abort", maxLabelWidth, controlsContainer), 1);
    }

    containerLayout->addWidget(controlsContainer);

    LOG_DEBUG("Sending simulateOnNode: {} {}", candidate.source.id, candidate.source.flowId);
    mServices->simulateOnNode(QString::fromStdString(candidate.source.id), QString::fromStdString(candidate.source.flowId),
                              maki::SimulationProperties{
                                  .widget = container,
                                  .highlight = highlight,
                              });
  }

  // Clean the controls
  if (candidates.isEmpty())
    for (const auto& candidate : mPreviousCandidates)
      mServices->simulateOnNode(QString::fromStdString(candidate.source.id), QString::fromStdString(candidate.source.flowId),
                                maki::SimulationProperties{
                                    .widget = nullptr,
                                });

  mPreviousCandidates = candidates;
}

QWidget* KodaGenerator::createControl(const QString& label, const QString& iconPath, const QString& event, int labelWidth, QWidget* parent)
{
  auto* control = new QWidget(parent);
  control->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

  auto* labelLayout = new QVBoxLayout(control);
  labelLayout->setContentsMargins(0, 0, 0, 0);
  labelLayout->setSpacing(4);

  auto* button = new SvgToolButton(iconPath, control);
  button->setFixedSize(30, 30);
  button->setAutoRaise(true);

  connect(button, &SvgToolButton::clicked, this, [this, event] {
    if (mSimulator)
      mSimulator->triggerEvent(event);
  });

  auto* qlabel = new QLabel(label, control);
  qlabel->setAlignment(Qt::AlignCenter);
  qlabel->setMinimumWidth(labelWidth);

  labelLayout->addWidget(button, 1, Qt::AlignVCenter | Qt::AlignHCenter);
  labelLayout->addWidget(qlabel, 0, Qt::AlignHCenter);

  return control;
}

std::optional<KodaGenerator::SimulationControlConfig> KodaGenerator::getConfigFromCandidate(const Candidate& candidate, const QString& label,
                                                                                            const maki::Theme& theme)
{
  if (label.contains("Result:Failure"))
  {
    return SimulationControlConfig{
        .text = REJECT_TEXT,
        .iconPath = ":/icons/reject.svg",
        .requiresAbort = false,
        .buttonColor = theme.statusColorError,
        .highlightColor = QColor(),
    };
  }
  else if (label.contains("Result:Success"))
  {
    if (candidate.source.kind == koda::MakiElementKind::Sync)
      return std::nullopt;

    return SimulationControlConfig{
        .text = ACCEPT_TEXT,
        .iconPath = ":/icons/accept.svg",
        .requiresAbort = false,
        .buttonColor = theme.statusColorInfo,
        .highlightColor = QColor(),
    };
  }
  else if (label.contains("Result:Done"))
  {
    if (candidate.source.kind != koda::MakiElementKind::Sync)
      return std::nullopt;

    return SimulationControlConfig{
        .text = ACCEPT_TEXT,
        .iconPath = ":/icons/accept.svg",
        .requiresAbort = false,
        .buttonColor = theme.statusColorInfo,
        .highlightColor = QColor(),
    };
  }
  else if (label.contains(".failure"))
  {
    return SimulationControlConfig{
        .text = "Failure",
        .iconPath = ":/icons/reject.svg",
        .buttonColor = theme.statusColorError,
        .highlightColor = theme.primaryColor,
    };
  }
  else if (label.contains(".success"))
  {
    return SimulationControlConfig{
        .text = "Success",
        .iconPath = ":/icons/accept.svg",
        .buttonColor = theme.statusColorInfo,
        .highlightColor = theme.primaryColor,
    };
  }
  else if (label.contains("api.trigger"))
  {
    return SimulationControlConfig{
        .text = "Start simulation",
        .iconPath = ":/icons/accept.svg",
        .requiresAbort = false,
        .buttonColor = theme.primaryColor,
        .highlightColor = theme.primaryColor,
    };
  }
  else if (label.contains("api.reset"))
  {
    return SimulationControlConfig{
        .text = "Reset task",
        .iconPath = ":/icons/reset.svg",
        .buttonColor = theme.primaryColor,
        .highlightColor = theme.primaryColor,
    };
  }

  return std::nullopt;
}

QVector<KodaGenerator::Candidate> KodaGenerator::collectCandidates(const QJsonObject& json)
{
  if (!json.contains("lifelines") || !json.value("lifelines").isArray() || json.value("lifelines").toArray().isEmpty())
    return {};

  if (!json.contains("states") || !json.value("states").isArray() || json.value("states").toArray().isEmpty())
    return {};

  QVector<Candidate> candidates;
  for (const auto& ll : json.value("lifelines").toArray())
  {
    auto lifeline = ll.toObject();
    if (!lifeline.contains("header") || !lifeline["header"].isObject())
      continue;

    auto header = lifeline["header"].toObject();
    if (!header.contains("instance") || !header["instance"].isString())
      continue;

    if (!lifeline.contains("labels") || !lifeline["labels"].isArray())
      continue;

    QStringList labels;
    const QString instanceName = header["instance"].toString();
    for (const auto& l : lifeline["labels"].toArray())
    {
      auto label = l.toObject();
      if (label.contains("illegal") && label["illegal"].isBool() && label["illegal"].toBool())
        continue;

      if (!label.contains("role") || !label["role"].isString())
        continue;

      if (!label.contains("text") || !label["text"].isString())
        continue;

      const auto text = label["text"].toString();
      if (text == "<defer>")
      {
        QTimer::singleShot(0, [this, text]() {
          LOG_DEBUG("Sending defer");
          if (mSimulator)
            mSimulator->triggerEvent(text);
        });

        return {};
      }

      const auto role = label["role"].toString();
      if (role != "requires" && role != "provides")
        continue;

      labels.push_back(text);
    }

    if (labels.empty())
      continue;

    LOG_INFO("Looking for source: {}", instanceName.toStdString());
    auto source = mTraceMap->sourceForEmitter(instanceName.toStdString());
    if (!source)
      continue;

    QString instanceStateValue = getCandidatesState(instanceName, json.value("states").toArray());
    candidates.append(Candidate{.instance = instanceName, .instanceState = instanceStateValue, .labels = labels, .source = source.value()});
  }

  return candidates;
}

QString KodaGenerator::getCandidatesState(const QString& instance, const QJsonArray& json)
{
  if (json.isEmpty())
    return QString();

  if (!json.last().isArray())
    return QString();

  LOG_INFO("Looking for state for candidate: {}", instance);
  for (const auto& state : json.last().toArray())
  {
    auto stateObj = state.toObject();
    if (!stateObj.contains("instance") || stateObj["instance"].toString() != instance)
      continue;

    if (!stateObj.contains("state") || !stateObj["state"].isArray() || stateObj["state"].toArray().isEmpty())
      continue;

    auto instanceState = stateObj["state"].toArray().last().toObject();
    if (!instanceState.contains("value") || !instanceState["value"].isString())
      continue;

    LOG_INFO("  Setting: {}", instanceState["value"].toString());
    return instanceState["value"].toString();
  }

  return QString();
}
