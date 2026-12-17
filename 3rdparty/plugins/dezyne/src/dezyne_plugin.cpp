#include "dezyne_plugin.h"

#include <QApplication>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QStandardPaths>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>

#include "actions/cpp_action.h"
#include "actions/dezyne_action.h"
#include "actions/simulate_action.h"
#include "actions/verify_action.h"
#include "ast/emitters/dezyne/dezyne_emitter.h"
#include "ast/ir_json.h"
#include "ast/koda_compiler.h"
#include "client/dezyne_simulator.h"
#include "client/simulation_scene.h"
#include "client/svg_tool_button.h"
#include "constants.h"
#include "licensing/axiom_licence_dialog.h"
#include "logging.h"
#include "mission_parameter.h"
#include "plugin/ilogging.h"
#include "plugin/ipipeline.h"
#include "plugin/isettings.h"
#include "trace/itraceability_service.h"

static const QString ACCEPT_TEXT = "Accept";
static const QString REJECT_TEXT = "Reject";

namespace maki
{
bool DezynePlugin::setup()
{
  if (!mSimulator)
  {
    mSimulator = new DezyneSimulator(this);
    connect(mSimulator, &DezyneSimulator::simulationStarted, this, &DezynePlugin::simulationStarted);
    connect(mSimulator, &DezyneSimulator::simulationUpdated, this, &DezynePlugin::simulationUpdated);
  }

  mSetupComplete = true;
  configureAxiomLicensing();
  return true;
}

bool DezynePlugin::tearDown()
{
  mSetupComplete = false;
  if (mLicenceDialog)
    delete mLicenceDialog.data();

  if (mLicenceManager)
    mLicenceManager->configure({});

  if (auto* ui = mServices->ui())
    ui->deregisterPlugin(languageName());

  return stopDaemon();
}

void DezynePlugin::setHostServices(maki::IHostServices* services)
{
  mServices = services;
  if (auto logger = mServices->logger())
  {
    logging::gSourceName = languageName().toStdString();
    logging::gSilentLog = false;
    logger->registerPlugin(languageName(), logging::gLogToStream);
  }

  buildSettings();

  if (auto pluginTab = mServices->ui())
    pluginTab->registerPlugin(languageName(), [this](QGraphicsScene* scene) { return createSimulationScene(scene, mLastUpdate); });
}

QList<std::shared_ptr<maki::IPipelineAction>> DezynePlugin::pipelineActions()
{
  return {
    std::make_shared<GenerateDezyneAction>(this),
    std::make_shared<GenerateCppAction>(this),
    std::make_shared<DezyneVerifyAction>(this),
    std::make_shared<DezyneSimulateAction>(this),
  };
}

// =================================================================
// For the plugin settings
void DezynePlugin::buildSettings()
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
  httpPort.setDefaultValue(maki::Value::createInt(3000));

  maki::RecordValue httpMetadata;
  httpMetadata["min"] = maki::Value::createInt(3000);
  httpMetadata["max"] = maki::Value::createInt(4000);
  httpPort.setMetadata(httpMetadata);

  httpPort.setType(koda::types::TypeReference::createInt());
  mSettings.push_back(httpPort);

  maki::SettingField idePort;
  idePort.setKey("idePort");
  idePort.setLabel("IDE Port");
  idePort.setDescription("IDE command listen port");
  idePort.setDefaultValue(maki::Value::createInt(3001));
  idePort.setType(koda::types::TypeReference::createInt());
  mSettings.push_back(idePort);

  maki::SettingField viewPort;
  viewPort.setKey("viewPort");
  viewPort.setLabel("View Port");
  viewPort.setDescription("Browser view listen port");
  viewPort.setDefaultValue(maki::Value::createInt(3002));
  viewPort.setType(koda::types::TypeReference::createInt());
  mSettings.push_back(viewPort);

  maki::SettingField editorPort;
  editorPort.setKey("editorPort");
  editorPort.setLabel("Editor Port");
  editorPort.setDescription("Editor listen port");
  editorPort.setDefaultValue(maki::Value::createInt(3003));
  editorPort.setType(koda::types::TypeReference::createInt());
  mSettings.push_back(editorPort);

  maki::SettingField debug;
  debug.setKey("debug");
  debug.setLabel("Debug");
  debug.setDescription("Enable debug output");
  debug.setDefaultValue(maki::Value::createBool(false));
  debug.setType(koda::types::TypeReference::createBool());
  mSettings.push_back(debug);

  maki::SettingField verbose;
  verbose.setKey("verbose");
  verbose.setLabel("Verbose");
  verbose.setDescription("Be more verbose, show progress");
  verbose.setDefaultValue(maki::Value::createBool(false));
  verbose.setType(koda::types::TypeReference::createBool());
  mSettings.push_back(verbose);

  maki::SettingField taskOnly;
  taskOnly.setKey("taskOnly");
  taskOnly.setLabel("Task only");
  taskOnly.setDescription("Only verify the top level task");
  taskOnly.setDefaultValue(maki::Value::createBool(false));
  taskOnly.setType(koda::types::TypeReference::createBool());
  mSettings.push_back(taskOnly);

  maki::SettingField validateOnSave;
  validateOnSave.setKey("validateOnSave");
  validateOnSave.setLabel("Validate on save");
  validateOnSave.setDescription("Validate the system on every save");
  validateOnSave.setDefaultValue(maki::Value::createBool(false));
  validateOnSave.setType(koda::types::TypeReference::createBool());
  mSettings.push_back(validateOnSave);

  maki::SettingField focusOnSimulation;
  focusOnSimulation.setKey("focusOnSimulation");
  focusOnSimulation.setLabel("Simulate with MAKI blocks");
  focusOnSimulation.setDescription("If set, the simulator will focus on the MAKI blocks instead of the sequence diagram");
  focusOnSimulation.setDefaultValue(maki::Value::createBool(true));
  focusOnSimulation.setType(koda::types::TypeReference::createBool());
  mSettings.push_back(focusOnSimulation);

  // The legacy toolchain remains the default. Explicitly enabling Axiom
  // selects its CLI/IDE and enables licence management, without credentials.
  maki::SettingField useAxiom;
  useAxiom.setKey("useAxiom");
  useAxiom.setLabel("Use Verum Axiom");
  useAxiom.setDescription("Use the Verum Axiom installation on PATH; open its licence manager on activation.");
  useAxiom.setDefaultValue(maki::Value::createBool(false));
  useAxiom.setType(koda::types::TypeReference::createBool());
  mSettings.push_back(useAxiom);

  maki::SettingField licenceDirectory;
  licenceDirectory.setKey("axiomLicenceDirectory");
  licenceDirectory.setLabel("Axiom licence directory");
  licenceDirectory.setDescription("Directory containing the Axiom licence files. "
                                  "Leave empty to use Axiom's default search paths.");

  licenceDirectory.setDefaultValue(maki::Value::createString(""));
  licenceDirectory.setType(koda::types::TypeReference::createString());

  mSettings.push_back(licenceDirectory);

  maki::SettingField autoRenew;
  autoRenew.setKey("autoRenewAxiomLicence");
  autoRenew.setLabel("Automatically renew Axiom licence");
  autoRenew.setDescription("Renew a valid personal Axiom licence file before it expires.");
  autoRenew.setDefaultValue(maki::Value::createBool(true));
  autoRenew.setType(koda::types::TypeReference::createBool());
  mSettings.push_back(autoRenew);
}

bool DezynePlugin::usesAxiom() const
{
  const auto field = getSetting("useAxiom");
  return field && field->getValue().toBool();
}

bool DezynePlugin::autoRenewsAxiomLicence() const
{
  const auto field = getSetting("autoRenewAxiomLicence");
  return !field || field->getValue().toBool();
}

QString DezynePlugin::configuredAxiomLicenceDir() const
{
  const auto field = getSetting("axiomLicenceDirectory");
  return !field ? QString() : field->getValue().toString();
}

void DezynePlugin::settingsChanged(const QVector<maki::SettingField>& settings)
{
  const bool wasAxiom = usesAxiom();
  const bool wasAutoRenew = autoRenewsAxiomLicence();
  const QString oldLicenceDir = configuredAxiomLicenceDir();

  maki::IPlugin::settingsChanged(settings);
  if (!mSetupComplete)
    return;

  const bool nowAxiom = usesAxiom();
  if (wasAxiom != nowAxiom)
  {
    stopDaemon();

    if (!nowAxiom && mLicenceDialog)
      delete mLicenceDialog.data();

    configureAxiomLicensing();
  }
  else if (nowAxiom && (wasAutoRenew != autoRenewsAxiomLicence() || oldLicenceDir != configuredAxiomLicenceDir()))
  {
    configureAxiomLicensing();
  }
}

void DezynePlugin::configureAxiomLicensing()
{
  if (!mLicenceManager)
    mLicenceManager = new AxiomLicenceManager(this);

  if (!usesAxiom())
  {
    mAxiomExecutable.clear();
    mLicenceManager->configure({});
    return;
  }

  mAxiomExecutable = QStandardPaths::findExecutable("axiom");
  if (mAxiomExecutable.isEmpty())
    mAxiomExecutable = "axiom";  // The manager will report FailedToStart.

  const auto directory = configuredAxiomLicenceDir();
  disconnect(mLicenceManager, &AxiomLicenceManager::finished, this, nullptr);
  connect(
    mLicenceManager, &AxiomLicenceManager::finished, this,
    [this](bool success, const QString& message) {
      if (!success)
        showAxiomLicenceDialog();
    },
    Qt::SingleShotConnection);
  mLicenceManager->configure(mAxiomExecutable, autoRenewsAxiomLicence(), directory);
}

void DezynePlugin::showAxiomLicenceDialog()
{
  // Pipeline actions may request the dialog on a worker; invoke this slot
  // through the plugin object's event loop instead of creating UI there.
  if (!mSetupComplete || !usesAxiom() || !qobject_cast<QApplication*>(QCoreApplication::instance()) || !mServices || !mServices->ui())
    return;

  if (!mLicenceManager)
    configureAxiomLicensing();

  if (!mLicenceDialog)
    mLicenceDialog = new AxiomLicenceDialog(mLicenceManager);

  if (auto* ui = mServices->ui(); ui)
    ui->showDialog(mLicenceDialog);

  mLicenceManager->checkLicence();
}

VoidResult DezynePlugin::checkAxiomLicence()
{
  if (!usesAxiom())
    return VoidResult();

  if (!mLicenceManager)
    return VoidResult::Failed("No license manager available");

  const auto executable = mAxiomExecutable.isEmpty() ? QStringLiteral("axiom") : mAxiomExecutable;
  const auto status = mLicenceManager->readStatus(executable);
  if (status.valid)
    return VoidResult();

  // Do not block a pipeline waiting for user authentication. Let the user
  // activate, then rerun the action. Never start a network session implicitly.
  QMetaObject::invokeMethod(this, &DezynePlugin::showAxiomLicenceDialog, Qt::QueuedConnection);
  return VoidResult::Failed("Axiom licence check failed: {}. Activate Axiom in the Dezyne plugin and retry.", status.error);
}

QString DezynePlugin::toolProgram(const QString& name)
{
  if (!usesAxiom())
    return name;

  // Axiom ships ide alongside its CLI. Resolve sibling commands rather than
  // accidentally running a legacy Dezyne executable elsewhere on PATH.
  const QFileInfo axiom(mAxiomExecutable);
  if (axiom.isAbsolute())
  {
    QStringList directories{axiom.absolutePath()};
    const QFileInfo canonical(axiom.canonicalFilePath());
    if (canonical.isAbsolute() && !directories.contains(canonical.absolutePath()))
      directories << canonical.absolutePath();
    if (const auto sibling = QStandardPaths::findExecutable(name, directories); !sibling.isEmpty())
      return sibling;

    // The distributions supply dzn for compatibility. If omitted, Axiom's
    // own code command is the supported front end.
    if (name == "dzn")
      return mAxiomExecutable;
#ifdef Q_OS_WIN
    return axiom.dir().filePath(name + ".exe");
#else
    return axiom.dir().filePath(name);
#endif
  }
  return name == "dzn" ? QStringLiteral("axiom") : name;
}

// =================================================================
// For the plugin actions
VoidResult DezynePlugin::verify(const maki::PipelineArtifact& artifact, const QDir& outputFolder, maki::IPipeline* pipeline)
{
  LOG_INFO("Running verification");

  if (!artifact.metadata.contains(dezyne::SOURCES))
    return Result<maki::PipelineArtifact>::Failed("verify, missing input sources");
  else if (!artifact.metadata.contains(dezyne::INCLUDES))
    return Result<maki::PipelineArtifact>::Failed("verify, missing input includes");
  else if (mServices == nullptr)
    return VoidResult::Failed("Cannot proceed with verification, no services provided");
  else if (pipeline == nullptr)
    return VoidResult::Failed("Cannot proceed with verification, no pipeline provided");
  else if (mServices->document() == nullptr)
    return VoidResult::Failed("Cannot proceed with verification, no document provided");

  if (mServices->document()->getnodes().isEmpty())
    return VoidResult::Failed("Nothing to verify");

  if (auto licence = checkAxiomLicence(); !licence)
    return VoidResult::Failed(licence.ErrorMessage());

  if (!startDaemon())
    return VoidResult::Failed("Failed to setup the daemon");

  const QStringList inputFiles = artifact.metadata[dezyne::SOURCES].toStringList();
  const QStringList includeFolders = artifact.metadata[dezyne::INCLUDES].toStringList();

  if (inputFiles.isEmpty())
  {
    LOG_INFO("Not verifying, no files provided");
    return VoidResult();
  }

  const auto httpPort = getSetting("httpPort");
  const auto idePort = getSetting("idePort");
  if (!httpPort || !koda::types::isInteger(httpPort->getType().primitiveKind()))
    return VoidResult::Failed("Invalid http port: {}", httpPort->getDefaultValue().toReadable());
  if (!idePort || !koda::types::isInteger(idePort->getType().primitiveKind()))
    return VoidResult::Failed("Invalid IDE port: {}", httpPort->getDefaultValue().toReadable());

  auto taskOnly = getSetting("taskOnly");
  pipeline->startGroup("Verification");
  for (const QString& f : inputFiles)
  {
    if (f.contains("/a_") || f.contains("types"))
      continue;
    if (f.contains("arbiter") || f.contains("/lib/"))
      continue;
    if (taskOnly && taskOnly->getValue().toBool() && !f.contains("_task"))
      continue;

    LOG_DEBUG("Will verify file: {}", f);
    const QString command = toolProgram("ide");
    QStringList arguments = {"verify", f};
    for (const auto& inc : includeFolders)
      arguments << "-I" << inc;

    // arguments.push_back("--http-port");
    // arguments.push_back(httpPort->getDefaultValue().toString());
    // arguments.push_back("--ide-port");
    // arguments.push_back(idePort->getDefaultValue().toString());

    QProcess* generate = new QProcess(this);
    if (usesAxiom() && mLicenceManager)
      generate->setProcessEnvironment(mLicenceManager->processEnvironment());
    generate->setProgram(command);
    generate->setArguments(arguments);

    pipeline->add(generate, maki::OnFail::STOP);
  }
  pipeline->endGroup();

  return VoidResult();
}

VoidResult DezynePlugin::simulate(const maki::PipelineArtifact& artifact)
{
  LOG_INFO("Running simulation");

  if (mServices == nullptr)
    return VoidResult::Failed("Cannot proceed with simulation, no services provided");
  else if (mServices->ui() == nullptr)
    return VoidResult::Failed("Cannot proceed with simulation, no plugin tab provided");
  else if (mServices->document() == nullptr)
    return VoidResult::Failed("Cannot proceed with simulation, no document provided");

  if (!artifact.paths.contains(dezyne::MODEL_DIR))
    return VoidResult::Failed("No model folder provided");
  if (!artifact.metadata.contains(dezyne::SOURCES))
    return VoidResult::Failed("No sources provided");
  if (!artifact.metadata.contains(dezyne::INCLUDES))
    return VoidResult::Failed("No includes provided");

  if (auto licence = checkAxiomLicence(); !licence)
    return VoidResult::Failed(licence.ErrorMessage());

  if (!startDaemon())
    return VoidResult::Failed("Failed to setup the daemon");

  const auto modelsFolder = artifact.paths[dezyne::MODEL_DIR].toString();
  const auto sourceFiles = artifact.metadata[dezyne::SOURCES].toStringList();
  const auto includeFolders = artifact.metadata[dezyne::INCLUDES].toStringList();
  const auto port = getSetting("idePort");
  if (!port || !koda::types::isInteger(port->getType().primitiveKind()))
    return VoidResult::Failed("Invalid IDE port configured: {}", port->getDefaultValue().toReadable());

  const auto portValue = port->getDefaultValue().toInt();
  for (const QString& file : sourceFiles)
  {
    if (!file.contains("_task"))
      continue;

    LOG_INFO("Will simulate: {}", file);

    mSimulator->setWorkingDirectory(modelsFolder);
    mSimulator->setSimulationModel(file);
    mSimulator->setSimulationIncludes(includeFolders);

    return mSimulator->startSimulation(portValue, QUuid::createUuid().toString());
  }

  return VoidResult();
}

Result<maki::PipelineArtifact> DezynePlugin::generateDezyne(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const maki::ValueMap& parameters,
                                                            maki::IPipeline* pipeline)
{
  if (mServices->document() == nullptr)
    return Result<maki::PipelineArtifact>::Failed("Cannot proceed with generation, no document provided");

  if (!artifact.metadata.contains(dezyne::KODA_IR_ARTIFACT_ID))
    return Result<maki::PipelineArtifact>::Failed("generateDezyne, missing input IR");

  const auto jsonIR = artifact.metadata[dezyne::KODA_IR_ARTIFACT_ID].toJsonObject();
  koda::IrArchive archive;
  ASSIGN_OR_RETURN_ON_FAILURE_AS(archive, koda::IrJson::fromJson(jsonIR), maki::PipelineArtifact);

  // Make sure the output is clean before the generation
  auto modelsOutputFolder = QDir(outputFolder.absolutePath() + "/dezyne");
  auto libOutputFolder = QDir(outputFolder.absolutePath() + "/dezyne/lib");
  if (modelsOutputFolder.exists())
    modelsOutputFolder.removeRecursively();

  modelsOutputFolder.mkpath(".");

  auto rosOutputFolder = QDir(outputFolder.absolutePath() + "/ros");
  if (rosOutputFolder.exists())
    rosOutputFolder.removeRecursively();

  koda::DezyneEmitter emitter;
  koda::CompilerOptions options;
  if (parameters.contains("Simulate"))
    options.simulation = parameters.at("Simulate").toBool();
  if (parameters.contains("Start wait"))
    options.startWait = parameters.at("Start wait").toDouble();
  if (parameters.contains("Verbose") && parameters.at("Verbose").toBool())
    options.verbose = 3;

  options.mappingWriter = std::make_shared<maki::trace::MappingWriter>("Dezyne", "KODA", dezyne::KODA_IR_ARTIFACT_ID.toStdString(), "Dezyne",
                                                                       dezyne::PLUGIN_NAME.toStdString());
  options.outputDir = modelsOutputFolder.absolutePath().toStdString();

  RETURN_ON_FAILURE_AS(emitter.generate(archive.program, archive.symbols, *mServices->document()->getTypesRegistry(), options), maki::PipelineArtifact);

  if (const auto* mapping = options.mappingWriter->mapping())
  {
    // mapping->print();
    if (const auto* traceability = mServices->traceability())
      RETURN_ON_FAILURE_AS(traceability->registerMapping(*mapping), maki::PipelineArtifact);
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

  mLastCreatedArtifact.paths = {
    {dezyne::MODEL_DIR, modelsOutputFolder.absolutePath()},
  };
  mLastCreatedArtifact.metadata = {
    {dezyne::SOURCES, outputFiles},
    {dezyne::INCLUDES, includeFolders},
  };

  return mLastCreatedArtifact;
}

Result<maki::PipelineArtifact> DezynePlugin::generateCpp(const maki::PipelineArtifact& artifact, const QDir& outputFolder, maki::IPipeline* pipeline)
{
  if (!artifact.metadata.contains(dezyne::SOURCES))
    return Result<maki::PipelineArtifact>::Failed("generateCpp, missing input sources");
  else if (!artifact.metadata.contains(dezyne::INCLUDES))
    return Result<maki::PipelineArtifact>::Failed("Missing input includes");

  if (auto licence = checkAxiomLicence(); !licence)
    return Result<maki::PipelineArtifact>::Failed(licence.ErrorMessage());

  if (!startDaemon())
    return Result<maki::PipelineArtifact>::Failed("Failed to setup the daemon");

  const QStringList inputFiles = artifact.metadata[dezyne::SOURCES].toStringList();
  const QStringList includeFolders = artifact.metadata[dezyne::INCLUDES].toStringList();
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
    const QString command = toolProgram("dzn");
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
    if (usesAxiom() && mLicenceManager)
      generate->setProcessEnvironment(mLicenceManager->processEnvironment());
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
    {dezyne::INCLUDE_DIR, mAssetDir->absoluteFilePath("dzn_files/include")},
    {dezyne::SOURCE_DIR, {mAssetDir->absoluteFilePath("dzn_files/src")}},
  };
  output.metadata = {
    {dezyne::SOURCES, outputSourceFiles},
    {dezyne::INCLUDES, outputHeaderFiles},
  };

  return output;
}

// =================================================================
// Daemon setup
bool DezynePlugin::startDaemon()
{
  if (mDaemon && mDaemon->state() != QProcess::ProcessState::NotRunning)
    return true;

  const auto httpPort = getSetting("httpPort");
  const auto idePort = getSetting("idePort");
  if (!httpPort || !koda::types::isInteger(httpPort->getType().primitiveKind()))
  {
    LOG_ERROR("Invalid http port: {}", httpPort->getDefaultValue().toReadable());
    return false;
  }
  if (!idePort || !koda::types::isInteger(idePort->getType().primitiveKind()))
  {
    LOG_ERROR("Invalid IDE port: {}", idePort->getDefaultValue().toReadable());
    return false;
  }

  LOG_DEBUG("Setting up daemon");
  stopDaemon();

  mDaemon = new QProcess(this);
  connect(mDaemon, &QProcess::started, this, []() { LOG_DEBUG("Process started"); });
  connect(mDaemon, &QProcess::readyReadStandardOutput, this,
          [daemon = mDaemon]() { LOG_DEBUG("{}", daemon->readAllStandardOutput().trimmed().toStdString()); });
  connect(mDaemon, &QProcess::readyReadStandardError, this, [daemon = mDaemon]() { LOG_DEBUG("{}", daemon->readAllStandardError().trimmed().toStdString()); });
  connect(mDaemon, &QProcess::finished, this,
          [](int exitCode, QProcess::ExitStatus status) { LOG_DEBUG("Daemon finished with code {} and status {}", exitCode, (int)status); });

  // Non-blocking start
  QStringList arguments = {"daemon"};
  const auto debug = getSetting("debug");

  if (debug && debug->getValue().toBool())
    arguments.push_back("--debug");

  arguments.push_back("--http-port");
  arguments.push_back(httpPort->getDefaultValue().toString());
  arguments.push_back("--ide-port");
  arguments.push_back(idePort->getDefaultValue().toString());

  mDaemon->setProgram(toolProgram("ide"));
  if (usesAxiom() && mLicenceManager)
    mDaemon->setProcessEnvironment(mLicenceManager->processEnvironment());

  mDaemon->setArguments(arguments);
  mDaemon->start();

  return mDaemon->waitForStarted();
}

bool DezynePlugin::stopDaemon()
{
  if (mSimulator)
    mSimulator->stopSimulation();

  if (!mDaemon)
    return true;

  if (mDaemon->state() == QProcess::NotRunning)
  {
    mDaemon->deleteLater();
    mDaemon = nullptr;
    return true;
  }

  mDaemon->terminate();
  bool terminate = mDaemon->waitForFinished(1000);
  if (!terminate)
  {
    mDaemon->kill();
    terminate = mDaemon->waitForFinished();
  }

  mDaemon->deleteLater();
  mDaemon = nullptr;
  return terminate;
}

void DezynePlugin::simulationStarted()
{
  if (!mServices)
    return;

  mSimulator->triggerEvent("api.trigger");

  if (auto pluginTab = mServices->ui())
  {
    LOG_INFO("Simulation started");
    pluginTab->openScene(languageName());
  }
}

void DezynePlugin::simulationUpdated(const QJsonObject& obj)
{
  LOG_DEBUG("Simulation updated");
  mLastUpdate = obj;
  if (auto ui = mServices->ui())
    ui->updateScene(languageName());
}

VoidResult DezynePlugin::createSimulationScene(QGraphicsScene* scene, const QJsonObject& obj)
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

  auto focus = getSetting("focusOnSimulation");
  if (focus && focus->getValue().toBool())
    highlightActiveNode(obj, scene, currentTheme);

  return VoidResult();
};

void DezynePlugin::highlightActiveNode(const QJsonObject& json, QGraphicsScene* currentScene, const maki::Theme& theme)
{
  if (!mServices)
    return;

  QString lastEvent;
  const auto trail = json.value("trail").toArray();
  if (!trail.isEmpty())
  {
    const auto emitterEvent = trail.last().toString();
    if (const auto* traceability = mServices->traceability())
    {
      const auto sources = traceability->resolveToMaki({
        .domain = "Dezyne",
        .artifactId = "dezyne",
        .kind = "event",
        .id = emitterEvent.toStdString(),
      });

      for (const auto& source : sources)
        LOG_DEBUG("Event originated from node {}", source.id);
    }

    lastEvent = emitterEvent;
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
                              maki::SimulationProperties{.widget = container, .highlight = highlight});
  }

  // Clean the controls
  if (candidates.isEmpty())
    for (const auto& candidate : mPreviousCandidates)
      mServices->simulateOnNode(QString::fromStdString(candidate.source.id), QString::fromStdString(candidate.source.flowId),
                                maki::SimulationProperties{.widget = nullptr});

  mPreviousCandidates = candidates;
}

QWidget* DezynePlugin::createControl(const QString& label, const QString& iconPath, const QString& event, int labelWidth, QWidget* parent)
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

std::optional<DezynePlugin::SimulationControlConfig> DezynePlugin::getConfigFromCandidate(const Candidate& candidate, const QString& label,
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
    // if (candidate.source.kind == maki::MakiElementKind::Sync)
    //   return std::nullopt;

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
    // if (candidate.source.kind != maki::MakiElementKind::Sync)
    //   return std::nullopt;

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

QVector<DezynePlugin::Candidate> DezynePlugin::collectCandidates(const QJsonObject& json)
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

    const auto* traceability = mServices->traceability();
    if (!traceability)
      continue;

    const auto sources = traceability->resolveToMaki({
      .domain = "Dezyne",
      .artifactId = "dezyne",
      .kind = "instance",
      .id = instanceName.toStdString(),
    });

    const auto instanceStateValue = getCandidatesState(instanceName, json.value("states").toArray());
    for (const auto& source : sources)
    {
      if (source.kind != maki::MakiElementKind::Node)
        continue;

      candidates.append(Candidate{
        .instance = instanceName,
        .instanceState = instanceStateValue,
        .labels = labels,
        .source = source,
      });
    }
  }

  return candidates;
}

QString DezynePlugin::getCandidatesState(const QString& instance, const QJsonArray& json)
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
}  // namespace maki
