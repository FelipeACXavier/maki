#include "generate_action.h"

#include "logging.h"
#include "pipeline_artifact.h"
#include "yasmin_plugin.h"

namespace maki
{
GenerateYasminAction::GenerateYasminAction(YasminPlugin* generator)
    : mGenerator(generator)
{
}

QString GenerateYasminAction::id() const
{
  return "yasmin.generate";
}

QString GenerateYasminAction::displayName() const
{
  return "Generate Yasmin";
}

QStringList GenerateYasminAction::consumes() const
{
  return {"koda.ir"};  // Diagram information
}

QStringList GenerateYasminAction::produces() const
{
  return {"yasmin.src"};
}

maki::ResultArtifacts GenerateYasminAction::run(const maki::PipelineContext& context, const maki::ValueMap& parameters, maki::IPipeline* pipeline)
{
  LOG_INFO("Running {}", id());
  // Get the canvas from the context
  const auto artifacts = context.artifactsOfType("koda.ir");
  if (artifacts.isEmpty())
    return maki::ResultArtifacts::Failed("No artifacts available, requires \"koda.ir\"");

  // Generate files
  const auto kodaIr = artifacts.at(0);
  auto generated = mGenerator->generate(kodaIr, context.buildDir, parameters, pipeline);
  if (!generated)
    return maki::ResultArtifacts::Failed(generated.ErrorMessage());

  maki::PipelineArtifact artifact = generated.Value();
  artifact.id = id();
  artifact.type = "yasmin.src";
  artifact.producer = id();

  return maki::Artifacts{artifact};
}
}  // namespace maki
