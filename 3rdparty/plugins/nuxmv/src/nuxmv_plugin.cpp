#include "nuxmv_plugin.h"

#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include "actions/generate_action.h"
#include "actions/verification_output.h"
#include "actions/verify_action.h"
#include "ast/emitters/nuxmv/nuxmv_emitter.h"
#include "ast/ir_json.h"
#include "ast/koda_compiler.h"
#include "ilogging.h"
#include "ipipeline.h"
#include "isettings.h"
#include "logging.h"
#include "trace/itraceability_service.h"

namespace maki
{
bool NuxmvPlugin::setup()
{
  return true;
}

bool NuxmvPlugin::tearDown()
{
  return true;
}

void NuxmvPlugin::setHostServices(maki::IHostServices* services)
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

QList<std::shared_ptr<maki::IPipelineAction>> NuxmvPlugin::pipelineActions()
{
  return {
    std::make_shared<GenerateNuxmvAction>(this),
    std::make_shared<NuxmvVerifyAction>(this),
  };
}

// =================================================================
// For the plugin settings
void NuxmvPlugin::buildSettings()
{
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

  maki::SettingField validateOnSave;
  validateOnSave.setKey("validateOnSave");
  validateOnSave.setLabel("Validate on save");
  validateOnSave.setDescription("Validate the system on every save");
  validateOnSave.setDefaultValue(false);
  validateOnSave.setType(Types::PropertyTypes::BOOLEAN);
  mSettings.push_back(validateOnSave);
}

// =================================================================
// For the plugin actions
VoidResult NuxmvPlugin::verify(const maki::PipelineArtifact& artifact, const NuxmvVerificationOptions& options, maki::IPipeline* pipeline)
{
  if (!pipeline)
    return VoidResult::Failed("Cannot proceed with verification, no pipeline provided");
  if (!artifact.metadata.contains("sources"))
    return VoidResult::Failed("verify, missing input sources");

  const auto sources = artifact.metadata.value("sources").toStringList();
  if (sources.isEmpty())
    return VoidResult::Failed("Nothing to verify, no NuXMV models provided");

  if (options.bmc && options.bound < 0)
    return VoidResult::Failed("BMC bound must be non-negative");
  if (options.memoryMiB < 0 || options.swapMiB < -1)
    return VoidResult::Failed("Invalid memory limits: RAM must be >= 0 and swap >= -1");

  const bool limitMemory = options.memoryMiB > 0 || options.swapMiB >= 0;
  QString scopeExecutable;
  if (limitMemory)
  {
#ifdef Q_OS_LINUX
    scopeExecutable = QStandardPaths::findExecutable("systemd-run");
    if (scopeExecutable.isEmpty())
      return VoidResult::Failed("Memory limits require systemd-run; set RAM to 0 and swap to -1 to disable them");
#else
    return VoidResult::Failed("Memory limits require Linux systemd; set RAM to 0 and swap to -1 to disable them");
#endif
  }

  const auto executable = QStandardPaths::findExecutable("nuXmv");
  if (executable.isEmpty())
    return VoidResult::Failed("nuXmv executable not found in PATH");

  // Validate all inputs before adding any processes to the pipeline.
  struct Model
  {
    QFileInfo file;
    std::size_t properties;
  };

  QList<Model> models;
  for (const auto& source : sources)
  {
    const QFileInfo file(source);
    if (!file.isFile() || file.suffix().compare("smv", Qt::CaseInsensitive) != 0)
      return VoidResult::Failed("verify, invalid NuXMV model: {}", source);

    QFile input(file.absoluteFilePath());
    if (!input.open(QIODevice::ReadOnly | QIODevice::Text))
      return VoidResult::Failed("verify, could not read model: {}", source);

    std::size_t properties = 0;
    while (!input.atEnd())
    {
      const auto line = input.readLine();
      if (nuxmv::isPropertyDeclaration({line.constData(), static_cast<std::size_t>(line.size())}))
      {
        ++properties;
        // The current KODA properties are LTL. Do not silently skip CTL or
        // invariant properties if a different generator is used in BMC mode.
        if (options.bmc && !line.trimmed().startsWith("LTLSPEC"))
          return VoidResult::Failed("BMC mode supports LTL properties only; use full verification for {}", source);
      }
    }
    if (input.error() != QFileDevice::NoError)
      return VoidResult::Failed("verify, could not read model: {}", source);

    models.append(Model{file, properties});
  }

  const auto verbose = getSetting("verbose");
  pipeline->startGroup("NuXMV Verification");
  for (const auto& model : models)
  {
    LOG_INFO("Verifying NuXMV model: {}", model.file.absoluteFilePath());

    // Full batch mode checks all properties; BMC searches up to the configured bound.
    // Cone-of-influence reduction avoids unrelated state variables.
    QStringList arguments;
    if (options.coneOfInfluence)
      arguments << "-coi";
    if (options.bmc)
      arguments << "-bmc" << "-bmc_length" << QString::number(options.bound);
    if (verbose && verbose->getValue().toBool())
      arguments << "-v" << "3";
    arguments << model.file.absoluteFilePath();

    auto* process = new QProcess(this);
    if (limitMemory)
    {
      QStringList scopeArgs{"--user", "--scope", "--quiet"};
      if (options.memoryMiB > 0)
        scopeArgs << "-p" << QString("MemoryMax=%1M").arg(options.memoryMiB);
      if (options.swapMiB >= 0)
        scopeArgs << "-p" << (options.swapMiB == 0 ? QString("MemorySwapMax=0") : QString("MemorySwapMax=%1M").arg(options.swapMiB));
      scopeArgs << "--" << executable;
      scopeArgs.append(arguments);
      process->setProgram(scopeExecutable);
      process->setArguments(scopeArgs);
    }
    else
    {
      process->setProgram(executable);
      process->setArguments(arguments);
    }
    process->setWorkingDirectory(model.file.absolutePath());
    process->setReadChannel(QProcess::StandardOutput);

    const auto output = std::make_shared<nuxmv::VerificationOutput>();
    // Register before pipeline->add(): the pipeline reads stdout in its own
    // directly connected readyReadStandardOutput slot. Peek, don't consume,
    // so the normal log still shows the entire counterexample.
    connect(process, &QProcess::readyReadStandardOutput, process, [process, output] {
      const auto chunk = process->peek(process->bytesAvailable());
      output->append({chunk.constData(), static_cast<std::size_t>(chunk.size())});
    });

    const auto added = pipeline->add(process, maki::OnFail::ALWAYS_EXECUTE,
                                     [output, expected = model.properties, file = model.file.fileName(), options](int& exitCode, QProcess::ExitStatus& status) {
                                       output->finish();
                                       if (status != QProcess::NormalExit || exitCode != 0)
                                         return;  // Preserve process failures and aborts.

                                       if (output->failed() > 0)
                                       {
                                         LOG_ERROR("NuXMV verification failed for {}: {} false properties", file, output->failed());
                                         exitCode = 1;
                                       }
                                       else if (options.bmc)
                                       {
                                         if (expected == 0)
                                           LOG_WARNING("NuXMV model {} contains no properties to verify", file);
                                         else
                                           LOG_INFO("NuXMV bounded check finished for {} (bound {}); no false verdict reported, not an unbounded proof", file,
                                                    options.bound);
                                       }
                                       else if (output->passed() != expected)
                                       {
                                         LOG_ERROR("NuXMV verification incomplete for {}: {} of {} property verdicts", file, output->passed(), expected);
                                         exitCode = 1;
                                       }
                                       else if (expected == 0)
                                         LOG_WARNING("NuXMV model {} contains no properties to verify", file);
                                       else
                                         LOG_INFO("NuXMV verification passed for {}: {} properties", file, output->passed());
                                     });

    if (!added)
    {
      delete process;
      pipeline->endGroup();
      return added;
    }
  }
  pipeline->endGroup();
  return {};
}

Result<maki::PipelineArtifact> NuxmvPlugin::generate(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const maki::ValueMap& parameters,
                                                     maki::IPipeline* pipeline)
{
  if (mServices->document() == nullptr)
    return Result<maki::PipelineArtifact>::Failed("Cannot proceed with generation, no document provided");

  if (!artifact.metadata.contains("koda.ir"))
    return Result<maki::PipelineArtifact>::Failed("generateNuxmv, missing input IR");

  const auto jsonIR = artifact.metadata["koda.ir"].toJsonObject();
  koda::IrArchive archive;
  ASSIGN_OR_RETURN_ON_FAILURE_AS(archive, koda::IrJson::fromJson(jsonIR), maki::PipelineArtifact);

  // Make sure the output is clean before the generation
  auto modelsOutputFolder = QDir(outputFolder.absolutePath() + "/nuxmv");
  if (modelsOutputFolder.exists())
    modelsOutputFolder.removeRecursively();

  modelsOutputFolder.mkpath(".");

  koda::NuXmvEmitter emitter;
  koda::CompilerOptions options;
  const auto verbose = getSetting("verbose");
  if (verbose && verbose->getValue().toBool())
    options.verbose = 3;

  options.mappingWriter = std::make_shared<maki::trace::MappingWriter>("Nuxmv", "KODA", "koda.ir", "Nuxmv", "Nuxmv");
  options.outputDir = modelsOutputFolder.absolutePath().toStdString();

  RETURN_ON_FAILURE_AS(emitter.generate(archive.program, archive.symbols, *mServices->document()->getTypesRegistry(), options), maki::PipelineArtifact);

  if (const auto* mapping = options.mappingWriter->mapping())
  {
    mapping->print();
    if (const auto* traceability = mServices->traceability())
      RETURN_ON_FAILURE_AS(traceability->registerMapping(*mapping), maki::PipelineArtifact);
  }

  // Finally, set the files to be verified
  // We don't need to verify the library files
  QStringList filters;
  filters << "*.smv";

  QStringList outputFiles = {};
  for (const auto& file : modelsOutputFolder.entryList(filters, QDir::Files))
    outputFiles << modelsOutputFolder.absoluteFilePath(file);

  maki::PipelineArtifact output;
  output.metadata = {
    {"sources", outputFiles},
  };

  return output;
}
}  // namespace maki
