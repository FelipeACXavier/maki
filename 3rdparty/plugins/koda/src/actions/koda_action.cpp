#include "koda_action.h"

#include <QString>
#include <QVector>

#include "../koda_generator.h"
#include "logging.h"
#include "pipeline_artifact.h"
#include "result.h"

GenerateKodaAction::GenerateKodaAction(KodaGenerator* generator)
    : mGenerator(generator)
{
}

QString GenerateKodaAction::id() const
{
  return "koda.generate_koda";
}

QString GenerateKodaAction::displayName() const
{
  return "Generate Koda";
}

QStringList GenerateKodaAction::consumes() const
{
  return {"maki"};  // Diagram information
}

QStringList GenerateKodaAction::produces() const
{
  return {"koda.ir"};
}

QVector<maki::ActionParameter> GenerateKodaAction::parameters() const
{
  return {
    maki::ActionParameter("Verbose", koda::types::TypeReference::createBool(), maki::Value::createBool(false)),
  };
}

maki::ResultArtifacts GenerateKodaAction::run(const maki::PipelineContext& context, const maki::ValueMap& parameters, maki::IPipeline* pipeline)
{
  LOG_INFO("Running {}", id());
  // Get the canvas from the context
  // const auto artifacts = context.artifactsOfType("maki");
  // if (artifacts.isEmpty())
  //   return VoidResult::Failed("No artifacts available, requires \"maki\"");

  // const auto maki = artifacts.at(0);
  // QVector<std::shared_ptr<INode>> nodes;
  // maki >> nodes;
  // for (const auto& n : nodes)
  //   LOG_DEBUG("Will explore node: {}", n->id());

  // Generate files
  auto output = mGenerator->generateKoda(maki::PipelineArtifact{}, parameters, context.buildDir);
  if (!output.IsSuccess())
    return maki::ResultArtifacts::Failed(output.ErrorMessage());

  // Add artefacts
  maki::PipelineArtifact artifact = output.Value();
  artifact.id = "koda.generated";
  artifact.type = "koda.ir";
  artifact.producer = id();

  return maki::Artifacts{artifact};
}
