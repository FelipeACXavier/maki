#include "generate_action.h"

#include "logging.h"
#include "nuxmv_plugin.h"
#include "pipeline_artifact.h"

namespace maki
{
GenerateNuxmvAction::GenerateNuxmvAction(NuxmvPlugin* generator)
    : mGenerator(generator)
{
}

QString GenerateNuxmvAction::id() const
{
  return "nuxmv.generate";
}

QString GenerateNuxmvAction::displayName() const
{
  return "Generate Nuxmv";
}

QStringList GenerateNuxmvAction::consumes() const
{
  return {"koda.ir"};  // Diagram information
}

QStringList GenerateNuxmvAction::produces() const
{
  return {"nuxmv.src"};
}

maki::ResultArtifacts GenerateNuxmvAction::run(const maki::PipelineContext& context, const maki::ValueMap& parameters, maki::IPipeline* pipeline)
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
  artifact.type = "nuxmv.src";
  artifact.producer = id();

  return maki::Artifacts{artifact};
}
}  // namespace maki
