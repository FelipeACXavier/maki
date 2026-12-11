#pragma once

#include <rclcpp/node.hpp>
#include <QJsonObject>

namespace maki
{
QJsonObject inspectRosGraph(rclcpp::Node& node);
}
