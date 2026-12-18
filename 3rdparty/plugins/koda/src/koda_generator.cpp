#include "koda_generator.h"

#include <QJsonDocument>

#include "actions/koda_action.h"
#include "ast/ir_json.h"
#include "ast/koda_compiler.h"
#include "logging.h"
#include "maki_to_koda.h"
#include "pipeline_artifact.h"
#include "plugin/idocument.h"
#include "plugin/ilogger.h"
#include "plugin/ipipeline.h"
#include "plugin/isettings.h"
#include "plugin/iui.h"
#include "result.h"
#include "trace/itraceability_service.h"
#include "typing/type_registry.h"

bool KodaGenerator::setup(const maki::PluginContext& context)
{
  return true;
}

bool KodaGenerator::tearDown()
{
  return true;
}

QVector<std::shared_ptr<maki::IPipelineAction>> KodaGenerator::pipelineActions()
{
  return {
    std::make_shared<GenerateKodaAction>(this),
  };
}

void KodaGenerator::publishErrors(const std::vector<koda::Error>& errors) const
{
  if (!errors.empty())
  {
    auto firstError = errors.front();
    if (auto* srv = services())
      srv->errorOnNode(QString::fromStdString(firstError.nodeId), QString::fromStdString(firstError.flowId), QString::fromStdString(firstError.message));
  }
}

Result<maki::PipelineArtifact> KodaGenerator::generateKoda(const maki::PipelineArtifact& artifact, const maki::ValueMap& parameters, const QDir& outputFolder)
{
  if (!outputFolder.exists())
    outputFolder.mkdir(".");

  LOG_DEBUG("Generating Koda files with {} nodes", services()->document()->getnodes().size());
  QString code = "";

  // Clean before generation
  const auto* typeRegistry = services()->document()->getTypesRegistry();

  auto makiAstWriter = std::make_shared<maki::trace::MappingWriter>("KODA", "maki", "maki.nodes", "KODA", "koda.ast");

  koda::MakiToKoda makiToKoda(typeRegistry, makiAstWriter);
  const auto missionParameters = services()->document()->getparameters();
  auto generated = makiToKoda.generate(services()->document(), missionParameters);
  publishErrors(makiToKoda.getErrors());
  if (!generated)
    return Result<maki::PipelineArtifact>::Failed(generated.ErrorMessage());

  if (const auto* mapping = makiAstWriter->mapping())
  {
    mapping->print();
    if (const auto* traceability = services()->traceability())
      RETURN_ON_FAILURE_AS(traceability->registerMapping(*mapping), maki::PipelineArtifact);
  }

  QString fileName = outputFolder.filePath("task.kd");
  QFile file(fileName);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return Result<maki::PipelineArtifact>::Failed("Failed to open device for writing: " + fileName.toStdString());

  QTextStream out(&file);
  out << generated.Value();
  file.close();

  // Generate the IR
  koda::Compiler compiler;

  koda::CompilerOptions options;
  options.ast = std::make_shared<koda::System>(makiToKoda.getAST());
  options.typeRegistry = std::make_shared<koda::types::TypeRegistry>(*services()->document()->getTypesRegistry());
  options.inputFile = fileName.toStdString();
  if (parameters.contains("Verbose") && parameters.at("Verbose").toBool())
    options.verbose = 3;

  options.mappingWriter = std::make_shared<maki::trace::MappingWriter>("KODA", "KODA", "koda.ast", "KODA", "koda.ir");

  RETURN_ON_FAILURE_AS(compiler.parse(options), maki::PipelineArtifact);
  RETURN_ON_FAILURE_AS(compiler.generate(), maki::PipelineArtifact);

  if (const auto* mapping = options.mappingWriter->mapping())
    if (const auto* traceability = services()->traceability())
      RETURN_ON_FAILURE_AS(traceability->registerMapping(*mapping), maki::PipelineArtifact);

  // Serialize it
  maki::PipelineArtifact output;
  const auto jsonIr = koda::IrJson::toJson(compiler.getIR(), compiler.getSymbols(), typeRegistry->allTypes());

  const auto json = QJsonDocument(jsonIr).toJson(QJsonDocument::Indented);
  QString jsonFileName = outputFolder.filePath("ir.json");
  QFile jsonFile(jsonFileName);
  if (jsonFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
  {
    jsonFile.write(json);
    jsonFile.close();
  }
  else
  {
    LOG_ERROR("Could not open file for writing: {}", jsonFileName);
  }

  // Add it to the output
  output.metadata = {
    {"sources", {fileName}},
    {"koda.ir", {jsonIr}},
  };

  return output;
}

void KodaGenerator::buildSettings(QVector<maki::SettingField>& settings)
{
  // maki::SettingField testSetting;
  // testSetting.setKey("testSetting");
  // testSetting.setLabel("HTTP Port");
  // testSetting.setDescription("Web server HTTP port");
  // testSetting.setDefaultValue(3000);
  // testSetting.setType(Types::PropertyTypes::INTEGER);
  // mSettings.push_back(testSetting);
}
