#include "yasmin_plugin.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QTimer>
#include <QVBoxLayout>

#include "actions/generate_action.h"
#include "ast/emitters/yasmin/yasmin_emitter.h"
#include "ast/ir_json.h"
#include "ast/koda_compiler.h"
#include "logging.h"
#include "plugin/ilogging.h"
#include "plugin/ipipeline.h"
#include "plugin/isettings.h"
#include "trace/itraceability_service.h"

namespace maki
{
bool YasminPlugin::setup()
{
  return true;
}

bool YasminPlugin::tearDown()
{
  return true;
}

void YasminPlugin::setHostServices(maki::IHostServices* services)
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

QList<std::shared_ptr<maki::IPipelineAction>> YasminPlugin::pipelineActions()
{
  return {
    std::make_shared<GenerateYasminAction>(this),
  };
}

// =================================================================
// For the plugin settings
void YasminPlugin::buildSettings()
{
  // maki::SettingField debug;
  // debug.setKey("debug");
  // debug.setLabel("Debug");
  // debug.setDescription("Enable debug output");
  // debug.setDefaultValue(false);
  // debug.setType(Types::PropertyTypes::BOOLEAN);
  // mSettings.push_back(debug);
  //
  // maki::SettingField verbose;
  // verbose.setKey("verbose");
  // verbose.setLabel("Verbose");
  // verbose.setDescription("Be more verbose, show progress");
  // verbose.setDefaultValue(false);
  // verbose.setType(Types::PropertyTypes::BOOLEAN);
  // mSettings.push_back(verbose);
  //
  // maki::SettingField validateOnSave;
  // validateOnSave.setKey("validateOnSave");
  // validateOnSave.setLabel("Validate on save");
  // validateOnSave.setDescription("Validate the system on every save");
  // validateOnSave.setDefaultValue(false);
  // validateOnSave.setType(Types::PropertyTypes::BOOLEAN);
  // mSettings.push_back(validateOnSave);
  //
  // maki::SettingField focusOnSimulation;
  // focusOnSimulation.setKey("focusOnSimulation");
  // focusOnSimulation.setLabel("Simulate with MAKI blocks");
  // focusOnSimulation.setDescription("If set, the simulator will focus on the MAKI blocks instead of the sequence diagram");
  // focusOnSimulation.setDefaultValue(true);
  // focusOnSimulation.setType(Types::PropertyTypes::BOOLEAN);
  // mSettings.push_back(focusOnSimulation);
}

// =================================================================
// For the plugin actions
Result<maki::PipelineArtifact> YasminPlugin::generate(const maki::PipelineArtifact& artifact, const QDir& outputFolder, const maki::ValueMap& parameters,
                                                      maki::IPipeline* pipeline)
{
  if (mServices->document() == nullptr)
    return Result<maki::PipelineArtifact>::Failed("Cannot proceed with generation, no document provided");

  if (!artifact.metadata.contains("koda.ir"))
    return Result<maki::PipelineArtifact>::Failed("generateYasmin, missing input IR");

  const auto jsonIR = artifact.metadata["koda.ir"].toJsonObject();
  koda::IrArchive archive;
  ASSIGN_OR_RETURN_ON_FAILURE_AS(archive, koda::IrJson::fromJson(jsonIR), maki::PipelineArtifact);

  // Make sure the output is clean before the generation
  auto modelsOutputFolder = QDir(outputFolder.absolutePath() + "/yasmin");
  if (modelsOutputFolder.exists())
    modelsOutputFolder.removeRecursively();

  modelsOutputFolder.mkpath(".");

  koda::YasminEmitter emitter;
  koda::CompilerOptions options;
  const auto verbose = getSetting("verbose");
  if (verbose && verbose->getValue().toBool())
    options.verbose = 3;

  options.mappingWriter = std::make_shared<maki::trace::MappingWriter>("Yasmin", "KODA", "koda.ir", "Yasmin", "Yasmin");
  options.outputDir = modelsOutputFolder.absolutePath().toStdString();

  RETURN_ON_FAILURE_AS(emitter.generate(archive.program, archive.symbols, *mServices->document()->getTypesRegistry(), options), maki::PipelineArtifact);

  if (const auto* mapping = options.mappingWriter->mapping())
  {
    mapping->print();
    if (const auto* traceability = mServices->traceability())
      RETURN_ON_FAILURE_AS(traceability->registerMapping(*mapping), maki::PipelineArtifact);
  }

  QStringList includeFolders = {};
  includeFolders << modelsOutputFolder.absolutePath();

  // Finally, set the files to be verified
  // We don't need to verify the library files
  QStringList filters;
  filters << "*.dzn";

  QStringList outputFiles = {};
  for (const auto& file : modelsOutputFolder.entryList(filters, QDir::Files))
    outputFiles << modelsOutputFolder.absoluteFilePath(file);

  maki::PipelineArtifact output;
  output.metadata = {
    {"sources", outputFiles},
    {"includes", includeFolders},
  };

  return output;
}
}  // namespace maki
