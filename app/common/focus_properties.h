#pragma once

#include <QColor>
#include <QString>

#include "plugin/simulation_properties.h"
#include "types.h"

namespace maki
{

class ControlWidget;

enum class FocusReason
{
  UNKNOWN = 0,
  SIMULATION,
  MESSAGE,
  INTERNAL,
  CLEAR,
  CLEAR_ALL,
  VERIFICATION
};

struct FocusProperties
{
  maki::ControlWidget* widget;
  QString message;
  QColor color;
  FocusReason reason;
  Types::VerificationStatus verificationStatus;

  static FocusProperties internal();
  static FocusProperties clear();
  static FocusProperties clearAll();
  static FocusProperties fromInfoMessage(const QString& message);
  static FocusProperties fromErrorMessage(const QString& message);
  static FocusProperties fromVerificationResult(Types::VerificationStatus status, const QString& message);
  static FocusProperties fromSimulation(const maki::SimulationProperties& properties);
};

}  // namespace maki
