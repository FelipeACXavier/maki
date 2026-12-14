#pragma once
#include <QString>
#include <QWidget>

#include "control_widget.h"
#include "types.h"

class IDocument;

namespace maki
{
class IPipeline;
class ISettings;
class IUI;
class ILogging;
class ITraceabilityService;

struct SimulationProperties
{
  maki::ControlWidget* widget;
  QColor highlight = QColor();
};

class IHostServices
{
public:
  virtual ~IHostServices() = default;

  virtual IDocument* document() const = 0;
  virtual ISettings* settings() const = 0;
  virtual IPipeline* pipeline() const = 0;
  virtual QString projectRoot() const = 0;
  virtual IUI* ui() const = 0;
  virtual ILogging* logger() const = 0;
  virtual ITraceabilityService* traceability() const = 0;

  virtual void verificationOnNode(const QString& nodeId, const QString& flowId, Types::VerificationStatus status, const QString& message) = 0;
  virtual void errorOnNode(const QString& nodeId, const QString& flowId, const QString& message) = 0;
  virtual void simulateOnNode(const QString& nodeId, const QString& flowId, SimulationProperties options) = 0;
};

}  // namespace maki
