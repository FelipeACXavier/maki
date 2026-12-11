#include "ros_graph_model.h"

#include <QJsonArray>
#include <QPair>
#include <algorithm>

namespace maki
{
namespace
{
QStringList typesOf(const QJsonObject& object)
{
  QStringList types;
  for (const auto& item : object.value("types").toArray()) types.append(item.toString());
  return types;
}

void addInterface(RosGraphModel& model, const QString& kind, const QString& name,
                  const QStringList& types, const QString& node = {}, const QString& role = {})
{
  if (name.isEmpty()) return;
  auto& interface = model.interfaces[RosGraphModel::key(kind, name)];
  interface.kind = kind;
  interface.name = name;
  for (const auto& type : types)
    if (!interface.types.contains(type)) interface.types.append(type);
  interface.types.sort();
  if (!node.isEmpty() && std::none_of(interface.endpoints.cbegin(), interface.endpoints.cend(),
      [&](const auto& endpoint) { return endpoint.node == node && endpoint.role == role; }))
    interface.endpoints.append({node, role});
}

// ROS actions are represented by hidden services. Identify their typed
// SendGoal/GetResult endpoints, not just arbitrary names containing _action.
void addAction(RosGraphModel& model, const QString& name, const QStringList& types,
               const QString& node = {}, const QString& serviceRole = {})
{
  QString suffix, typeSuffix;
  if (name.endsWith("/_action/send_goal"))
  {
    suffix = "/_action/send_goal";
    typeSuffix = "_SendGoal";
  }
  else if (name.endsWith("/_action/get_result"))
  {
    suffix = "/_action/get_result";
    typeSuffix = "_GetResult";
  }
  else return;
  QStringList actionTypes;
  for (const auto& type : types)
    if (type.contains("/action/") && type.endsWith(typeSuffix))
      actionTypes.append(type.left(type.size() - typeSuffix.size()));
  if (actionTypes.isEmpty()) return;
  addInterface(model, "action", name.left(name.size() - suffix.size()), actionTypes, node,
               serviceRole == "Server" ? "Server" : (serviceRole == "Client" ? "Client" : QString{}));
}
}  // namespace

QString RosGraphModel::key(const QString& kind, const QString& name) { return kind + ':' + name; }

bool RosGraphModel::internalNode(const QString& name)
{
  return name.startsWith("/maki_parameter_tool_") || name.startsWith("/maki_graph_tool_") || name.contains("/_");
}

bool RosGraphModel::internalInterface(const RosGraphInterface& interface)
{
  const auto& name = interface.name;
  if (name.contains("/_") || name == "/rosout" || name == "/parameter_events") return true;
  if (interface.kind == "service")
    for (const auto& type : interface.types)
      if (type.startsWith("rcl_interfaces/srv/") &&
          (name.endsWith("/get_parameters") || name.endsWith("/get_parameter_types") ||
           name.endsWith("/describe_parameters") || name.endsWith("/list_parameters") ||
           name.endsWith("/set_parameters") || name.endsWith("/set_parameters_atomically"))) return true;
  return false;
}

RosGraphModel RosGraphModel::fromSnapshot(const QJsonObject& snapshot)
{
  RosGraphModel result;
  for (const auto& pair : {qMakePair(QStringLiteral("topics"), QStringLiteral("topic")),
                           qMakePair(QStringLiteral("services"), QStringLiteral("service"))})
    for (const auto& item : snapshot.value(pair.first).toArray())
    {
      const auto data = item.toObject();
      const auto name = data.value("name").toString();
      const auto types = typesOf(data);
      addInterface(result, pair.second, name, types);
      if (pair.second == "service") addAction(result, name, types);
    }
  struct Role { const char* field; const char* kind; const char* role; };
  const Role roles[] = {{"publishers", "topic", "Publisher"}, {"subscribers", "topic", "Subscriber"},
                        {"servers", "service", "Server"}, {"clients", "service", "Client"}};
  for (const auto& item : snapshot.value("nodes").toArray())
  {
    const auto node = item.toObject();
    const auto nodeName = node.value("name").toString();
    if (nodeName.isEmpty()) continue;
    result.nodes.insert(nodeName, node.value("error").toString());
    for (const auto& role : roles)
      for (const auto& entry : node.value(QLatin1String(role.field)).toArray())
      {
        const auto data = entry.toObject();
        const auto name = data.value("name").toString();
        const auto types = typesOf(data);
        addInterface(result, QLatin1String(role.kind), name, types, nodeName, QLatin1String(role.role));
        if (QLatin1String(role.kind) == "service") addAction(result, name, types, nodeName, QLatin1String(role.role));
      }
  }
  for (auto& interface : result.interfaces)
    std::sort(interface.endpoints.begin(), interface.endpoints.end(), [](const auto& a, const auto& b) {
      return a.node == b.node ? a.role < b.role : a.node < b.node;
    });
  return result;
}

QVector<RosGraphInterface> RosGraphModel::interfacesOf(const QString& node, bool showInternal) const
{
  QVector<RosGraphInterface> result;
  for (const auto& interface : interfaces)
    if ((showInternal || !internalInterface(interface)) &&
        std::any_of(interface.endpoints.cbegin(), interface.endpoints.cend(), [&](const auto& endpoint) { return endpoint.node == node; }))
      result.append(interface);
  return result;
}
}  // namespace maki
