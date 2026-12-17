#include "host_services.h"

#include "document/save_info.h"
#include "plugin/idocument.h"
#include "plugin/ilogging.h"
#include "plugin/ipipeline.h"
#include "plugin/iui.h"

HostServices::HostServices(maki::IPipeline* pipeline, maki::ISettings* settings, const QString& root, QObject* parent)
    : QObject(parent)
    , mPipeline(pipeline)
    , mSettings(settings)
    , mPluginTab(nullptr)
    , mLogger(nullptr)
    , mRoot(root)
{
}

void HostServices::setPluginTab(maki::IUI* tab)
{
  mPluginTab = tab;
}

void HostServices::setLogger(maki::ILogging* logger)
{
  mLogger = logger;
}

void HostServices::setTraceability(maki::ITraceabilityService* traceability)
{
  mTraceability = traceability;
}

IDocument* HostServices::document() const
{
  return &SaveInfo::instance();
}

maki::ISettings* HostServices::settings() const
{
  return mSettings;
}

maki::IPipeline* HostServices::pipeline() const
{
  return mPipeline;
}

maki::IUI* HostServices::ui() const
{
  return mPluginTab;
}

QString HostServices::projectRoot() const
{
  return mRoot;
}

maki::ILogging* HostServices::logger() const
{
  return mLogger;
}

maki::ITraceabilityService* HostServices::traceability() const
{
  return mTraceability;
}

void HostServices::verificationOnNode(const QString& nodeId, const QString& flowId, Types::VerificationStatus status, const QString& message)
{
  emit onFocusOnNode(nodeId, flowId, maki::FocusProperties::fromVerificationResult(status, message));
}

void HostServices::errorOnNode(const QString& nodeId, const QString& flowId, const QString& message)
{
  emit onFocusOnNode(nodeId, flowId, maki::FocusProperties::fromErrorMessage(message));
}

void HostServices::simulateOnNode(const QString& nodeId, const QString& flowId, maki::SimulationProperties properties)
{
  emit onFocusOnNode(nodeId, flowId, maki::FocusProperties::fromSimulation(properties));
}
