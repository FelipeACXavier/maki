#pragma once

#include <rcl_interfaces/msg/parameter_value.hpp>
#include <QString>

namespace maki::ros_parameters
{
QString typeName(int type);
QString valueText(const rcl_interfaces::msg::ParameterValue& value);
rcl_interfaces::msg::ParameterValue parseValue(const QString& text, int type);
}  // namespace maki::ros_parameters
