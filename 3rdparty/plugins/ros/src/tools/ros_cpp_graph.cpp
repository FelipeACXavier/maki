#include "ros_cpp_graph.h"

#include <QJsonArray>
#include <QStringList>
#include <set>
#include <exception>
#include <string>
#include <utility>

namespace maki
{
namespace
{
QString text(const std::string& value) { return QString::fromStdString(value); }

template<typename NamesAndTypes>
QJsonArray entries(const NamesAndTypes& input)
{
  QJsonArray result;
  for (const auto& [name, rawTypes] : input)
  {
    QJsonArray types;
    for (const auto& type : std::set<std::string>(rawTypes.begin(), rawTypes.end()))
      types.append(text(type));
    result.append(QJsonObject{{"name", text(name)}, {"types", types}});
  }
  return result;
}
}  // namespace

QJsonObject inspectRosGraph(rclcpp::Node& node)
{
  auto graph = node.get_node_graph_interface();
  const auto names = graph->get_node_names_and_namespaces();
  const auto topics = entries(graph->get_topic_names_and_types());
  const auto services = entries(graph->get_service_names_and_types());
  QJsonArray nodes;
  for (const auto& [name, ns] : std::set<std::pair<std::string, std::string>>(names.begin(), names.end()))
  {
    auto fullName = text(ns);
    if (!fullName.endsWith('/')) fullName += '/';
    fullName += text(name);
    QJsonObject entry{{"name", fullName}};
    QStringList errors;
    const auto query = [&](const char* field, auto getter) {
      try { entry.insert(QLatin1String(field), entries(getter())); }
      catch (const std::exception& error)
      {
        entry.insert(QLatin1String(field), QJsonArray{});
        errors.append(QString::fromLatin1(field) + ": " + QString::fromUtf8(error.what()));
      }
    };
    query("publishers", [&] { return graph->get_publisher_names_and_types_by_node(name, ns); });
    query("subscribers", [&] { return graph->get_subscriber_names_and_types_by_node(name, ns); });
    query("servers", [&] { return graph->get_service_names_and_types_by_node(name, ns); });
    query("clients", [&] { return graph->get_client_names_and_types_by_node(name, ns); });
    entry.insert("error", errors.join('\n'));
    nodes.append(entry);
  }
  return {{"ok", true}, {"nodes", nodes}, {"topics", topics}, {"services", services}};
}
}  // namespace maki
