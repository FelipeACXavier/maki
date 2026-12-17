#include "ollama_plugin.h"

#include <memory>

#include "actions/explain_action.h"
#include "logging.h"
#include "pipeline_action.h"
#include "pipeline_artifact.h"
#include "plugin/ilogging.h"
#include "plugin/ipipeline.h"
#include "plugin/isettings.h"

namespace maki
{
bool OllamaPlugin::setup()
{
  return true;
}

bool OllamaPlugin::tearDown()
{
  return true;
}

void OllamaPlugin::setHostServices(maki::IHostServices* services)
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

Result<maki::PipelineArtifact> OllamaPlugin::sendRequest(const QString& request, maki::IPipeline* pipeline)
{
  pipeline->startGroup("Ollama request");

  const QString command = "ollama";
  QStringList arguments = {
    "run",
    "qwen2.5-coder:7b-instruct",
    request,
  };

  LOG_DEBUG("Sending prompt: {}", arguments.join("\n"));

  QProcess* generate = new QProcess(this);
  generate->setProgram(command);
  generate->setArguments(arguments);

  pipeline->add(generate, maki::OnFail::STOP);
  pipeline->endGroup();

  return maki::PipelineArtifact{};
}

QList<std::shared_ptr<maki::IPipelineAction>> OllamaPlugin::pipelineActions()
{
  return {
    std::make_shared<OllamaExplainAction>(this),
  };
}

}  // namespace maki
