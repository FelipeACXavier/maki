#include "verify_action.h"

#include "logging.h"
#include "nuxmv_plugin.h"
#include "typing/type_reference.h"

namespace maki
{
NuxmvVerifyAction::NuxmvVerifyAction(NuxmvPlugin* generator)
    : mGenerator(generator)
{
}

QString NuxmvVerifyAction::id() const
{
  return "nuxmv.verify";
}

QString NuxmvVerifyAction::displayName() const
{
  return "Verify Nuxmv";
}

QStringList NuxmvVerifyAction::consumes() const
{
  return {"nuxmv.src"};
}

QStringList NuxmvVerifyAction::produces() const
{
  return {};
}

maki::ValueMap NuxmvVerifyAction::defaultParameters() const
{
  const NuxmvVerificationOptions defaults;
  return {
    {"BMC", maki::Value::createBool(defaults.bmc)},
    {"BMC bound", maki::Value::createInt(defaults.bound)},
    {"Cone of influence", maki::Value::createBool(defaults.coneOfInfluence)},
    {"Memory limit (MiB)", maki::Value::createInt(defaults.memoryMiB)},
    {"Swap limit (MiB)", maki::Value::createInt(defaults.swapMiB)},
  };
}

QVector<maki::ActionParameter> NuxmvVerifyAction::parameters() const
{
  const NuxmvVerificationOptions defaults;
  return {
    {"BMC", koda::types::TypeReference::createBool(), maki::Value::createBool(defaults.bmc)},
    {"BMC bound", koda::types::TypeReference::createInt(), maki::Value::createInt(defaults.bound)},
    {"Cone of influence", koda::types::TypeReference::createBool(), maki::Value::createBool(defaults.coneOfInfluence)},
    {"Memory limit (MiB)", koda::types::TypeReference::createInt(), maki::Value::createInt(defaults.memoryMiB)},
    {"Swap limit (MiB)", koda::types::TypeReference::createInt(), maki::Value::createInt(defaults.swapMiB)},
  };
}

maki::ResultArtifacts NuxmvVerifyAction::run(const maki::PipelineContext& context, const maki::ValueMap& parameters, maki::IPipeline* pipeline)
{
  LOG_INFO("Running {}", id());

  // Older pipeline graphs may not specify all the new parameters.
  const auto defaults = defaultParameters();
  auto values = defaults;
  for (const auto& [key, value] : parameters)
    if (const auto it = defaults.find(key); it != defaults.end())
    {
      LOG_DEBUG("{} {} vs {}", it->second.isBool(), it->second.isInt(), (int)value.kind());
      if ((it->second.isBool() && !value.isBool()) || (it->second.isInt() && !value.isInt()))
        return maki::ResultArtifacts::Failed("Invalid NuXMV verification parameter: {}", key);

      values.insert_or_assign(key, value);
    }

  NuxmvVerificationOptions options;
  options.bmc = values.at("BMC").toBool();
  options.bound = values.at("BMC bound").toInt();
  options.coneOfInfluence = values.at("Cone of influence").toBool();
  options.memoryMiB = values.at("Memory limit (MiB)").toInt();
  options.swapMiB = values.at("Swap limit (MiB)").toInt();

  const auto artifacts = context.artifactsOfType("nuxmv.src");
  if (artifacts.isEmpty())
    return maki::ResultArtifacts::Failed("No artifacts available, requires \"nuxmv.src\"");

  // Merge source artifacts so all produced task models are checked in one group.
  QStringList sources;
  for (const auto& artifact : artifacts)
  {
    if (!artifact.metadata.contains("sources"))
      return maki::ResultArtifacts::Failed("verify, missing input sources");
    sources.append(artifact.metadata.value("sources").toStringList());
  }
  sources.removeDuplicates();

  maki::PipelineArtifact input;
  input.metadata.insert("sources", sources);
  const auto verified = mGenerator->verify(input, options, pipeline);
  if (!verified)
    return maki::ResultArtifacts::Failed(verified.ErrorMessage());

  return maki::Artifacts();
}
}  // namespace maki
