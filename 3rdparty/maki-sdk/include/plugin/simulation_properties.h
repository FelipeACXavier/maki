#pragma once

#include "control_widget.h"

namespace maki
{
struct SimulationProperties
{
  maki::ControlWidget* widget = nullptr;
  QColor highlight = QColor();
};
}  // namespace maki
