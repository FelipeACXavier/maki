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
#include "logging.h"
#include "plugin/ilogging.h"
#include "plugin/ipipeline.h"
#include "plugin/isettings.h"
#include "trace/itraceability_service.h"
#include "types.h"
#include "typing/type_reference.h"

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

  maki::SettingField validateOnSave;
  validateOnSave.setKey("validateOnSave");
  validateOnSave.setLabel("Validate on save");
  validateOnSave.setDescription("Validate the system on every save");
  validateOnSave.setDefaultValue(maki::Value::createBool(false));
  validateOnSave.setType(koda::types::TypeReference::createBool());
  mSettings.push_back(validateOnSave);
}

// =================================================================
// For the plugin actionsPcan
VoidResult NuxmvPlugin::verify(const maki::PipelineArtifact& artifact, const NuxmvVerificationOptions& options, maki::IPipeline* pipeline)
{
  if (!pipeline)
    return VoidResult::Failed("Cannot proceed with verification, no pipeline provided");
  if (!artifact.metadata.contains("sources"))
    return VoidResult::Failed("verify, missing input sources");

  const auto sources = artifact.metadata.value("sources").toStringList();
  if (sources.isEmpty())
    return VoidResult::Failed("Nothing to verify, no Nuxmv models provided");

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
  struct Job
  {
    QFileInfo file;
    QString propertyName;
    qsizetype index;
    std::optional<MakiElementRef> target;
  };

  QList<Job> jobs;
  // Generated KODA models have one named LTLSPEC per line. In a homogeneous
  // property database the zero-based declaration index selects that property.
  static const QRegularExpression declaration(R"(^\s*(LTLSPEC|CTLSPEC|INVARSPEC|SPEC)\s+NAME\s+([A-Za-z_][A-Za-z0-9_]*)\s*:=)");
  for (const auto& source : sources)
  {
    const QFileInfo file(source);
    if (!file.isFile() || file.suffix().compare("smv", Qt::CaseInsensitive) != 0)
      return VoidResult::Failed("verify, invalid Nuxmv model: {}", source);

    QFile input(file.absoluteFilePath());
    if (!input.open(QIODevice::ReadOnly | QIODevice::Text))
      return VoidResult::Failed("verify, could not read model: {}", source);

    qsizetype index = 0;
    QString kind;
    QSet<QString> propertyNames;

    while (!input.atEnd())
    {
      const auto line = input.readLine();
      if (!nuxmv::isPropertyDeclaration({line.constData(), static_cast<std::size_t>(line.size())}))
      {
        // The current emitter never generates these kinds. Do not ignore a
        // declaration that could change the property database's numbering.
        const auto trimmed = line.trimmed();
        if (trimmed.startsWith("PSLSPEC ") || trimmed.startsWith("COMPUTE "))
          return VoidResult::Failed("Unsupported property declaration in {}", source);

        continue;
      }

      const auto match = declaration.match(QString::fromUtf8(line));
      if (!match.hasMatch())
        return VoidResult::Failed("Expected a named Nuxmv property in {}", source);

      auto propertyKind = match.captured(1);
      if (propertyKind == "SPEC")
        propertyKind = "CTLSPEC";

      if (options.bmc && propertyKind != "LTLSPEC")
        return VoidResult::Failed("BMC mode supports LTL properties only; use full verification for {}", source);

      if (!kind.isEmpty() && kind != propertyKind)
        return VoidResult::Failed("Per-property verification requires one property kind per model: {}", source);
      kind = propertyKind;

      const auto name = match.captured(2);
      if (propertyNames.contains(name))
        return VoidResult::Failed("Duplicate Nuxmv property '{}' in {}", name, source);
      propertyNames.insert(name);

      // Scope matches SemanticCompiler::compileProperties: model.name()
      // is exactly the basename of the written .smv file.
      const trace::Reference reference{
        .domain = "Nuxmv",
        .artifactId = "Nuxmv",
        .kind = "property",
        .id = name.toStdString(),
        .scope = file.completeBaseName().toStdString(),
      };

      std::optional<MakiElementRef> target;
      if (const auto* traceability = mServices ? mServices->traceability() : nullptr)
      {
        const auto refs = traceability->resolveToMaki(reference);
        for (const auto& ref : refs)
        {
          if (ref.kind != MakiElementKind::Node || ref.id.empty() || ref.flowId.empty())
            continue;
          if (!target)
            target = ref;
          else if (*target != ref)
            return VoidResult::Failed("Ambiguous MAKI result node for property '{}' in {}", name, source);
        }
      }

      if (!target)
        LOG_WARNING("No MAKI result node mapping for {}::{}; verdict will still be logged", file.completeBaseName(), name);

      jobs.append(Job{file, name, index++, target});
    }

    if (input.error() != QFileDevice::NoError)
      return VoidResult::Failed("verify, could not read model: {}", source);

    if (index == 0)
      LOG_WARNING("Nuxmv model {} contains no properties to verify", file.fileName());
  }

  if (jobs.isEmpty())
    return {};

  struct BatchResult
  {
    bool violated = false;
    bool incomplete = false;
  };

  const auto batch = std::make_shared<BatchResult>();
  const auto verbose = getSetting("verbose");
  pipeline->startGroup("Nuxmv Verification");
  for (qsizetype i = 0; i < jobs.size(); ++i)
  {
    const auto& job = jobs.at(i);
    const auto label = job.file.completeBaseName() + "::" + job.propertyName;
    const auto publish = [this, target = job.target](Types::VerificationStatus status, const QString& detail) {
      if (target && mServices)
        mServices->verificationOnNode(QString::fromStdString(target->id), QString::fromStdString(target->flowId), status, detail);
    };

    // Reset earlier results, including jobs not reached after a cancellation.
    publish(Types::VerificationStatus::NotVerified, {});

    // Use "-dcx" to disable counter examples
    QStringList arguments{"-n", QString::number(job.index)};
    if (options.coneOfInfluence)
      arguments << "-coi";
    if (options.bmc)
      arguments << "-bmc" << "-bmc_length" << QString::number(options.bound);
    if (verbose && verbose->getValue().toBool())
      arguments << "-v" << "3";
    arguments << job.file.absoluteFilePath();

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
    process->setWorkingDirectory(job.file.absolutePath());
    process->setReadChannel(QProcess::StandardOutput);

    const auto output = std::make_shared<nuxmv::VerificationOutput>();
    // Register before the pipeline's stdout consumer, as before.
    connect(process, &QProcess::readyReadStandardOutput, process, [process, output] {
      const auto chunk = process->peek(process->bytesAvailable());
      output->append({chunk.constData(), static_cast<std::size_t>(chunk.size())});
    });

    connect(process, &QProcess::started, process, [label] { LOG_INFO("Verifying Nuxmv property {}", label); });
    connect(process, &QProcess::errorOccurred, process, [publish, process](QProcess::ProcessError error) {
      // The pipeline does not get a finished callback on FailedToStart.
      if (error == QProcess::FailedToStart)
        publish(Types::VerificationStatus::Error, process->errorString());
    });
    const auto added = pipeline->add(process, maki::OnFail::ALWAYS_EXECUTE,
                                     [output, publish, batch, label, options, last = (i + 1 == jobs.size())](int& exitCode, QProcess::ExitStatus& status) {
                                       output->finish();
                                       if (status != QProcess::NormalExit || exitCode != 0)
                                       {
                                         publish(Types::VerificationStatus::Error, QString("nuXmv process failed (exit code %1)").arg(exitCode));
                                         return;  // Real process failures preserve the pipeline's stop behaviour.
                                       }

                                       const auto passed = output->passed();
                                       const auto failed = output->failed();
                                       if (passed == 0 && failed == 1)
                                       {
                                         publish(Types::VerificationStatus::Violated, "Property is false");
                                         LOG_ERROR("Nuxmv property violated: {}", label);
                                         batch->violated = true;
                                       }
                                       else if (options.bmc && failed == 0 && passed <= 1)
                                       {
                                         publish(Types::VerificationStatus::Checked,
                                                 QString("No violation reported up to bound %1; not an unbounded proof").arg(options.bound));
                                         LOG_INFO("Nuxmv bounded check finished for {} (bound {})", label, options.bound);
                                       }
                                       else if (passed == 1 && failed == 0)
                                       {
                                         publish(Types::VerificationStatus::Satisfied, "Property is true");
                                         LOG_INFO("Nuxmv property satisfied: {}", label);
                                       }
                                       else
                                       {
                                         publish(Types::VerificationStatus::Error, "Missing or ambiguous verification verdict");
                                         LOG_ERROR("Nuxmv verification incomplete for {}: {} true, {} false verdicts", label, passed, failed);
                                         batch->incomplete = true;
                                       }

                                       // A false property is not a failed process. Let all property checks
                                       // finish, then retain the original pipeline failure gate as a whole.
                                       if (last && (batch->violated || batch->incomplete))
                                         exitCode = 1;
                                     },
                                     {"***"});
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

  // Count the propoerties
  int propertyCount = 0;
  for (const auto& c : archive.program.components)
    propertyCount += c.properties.size();

  maki::PipelineArtifact output;
  output.metadata = {
    {"sources", outputFiles},
    {"property_count", propertyCount},
  };

  return output;
}
}  // namespace maki
