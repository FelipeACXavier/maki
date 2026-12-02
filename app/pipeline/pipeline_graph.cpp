#include "pipeline_graph.h"

#include <QFile>
#include <QJsonArray>
#include <memory>

#include "document/node_info.h"
#include "document/transition_info.h"
#include "keys.h"
#include "logging.h"

namespace maki
{
Result<PipelineNode> PipelineNode::fromJson(const QJsonObject& object)
{
  if (!object.contains(ConfigKeys::ID))
    return Result<PipelineNode>::Failed("Missing node id");
  else if (!object.contains(ConfigKeys::ACTION_ID))
    return Result<PipelineNode>::Failed("Missing node actionId");

  PipelineNode node;
  node.id = object[ConfigKeys::ID].toString();
  node.actionId = object[ConfigKeys::ACTION_ID].toString();

  if (object.contains(ConfigKeys::PARAMETERS) && object[ConfigKeys::PARAMETERS].isArray())
  {
    for (const auto& obj : object[ConfigKeys::PARAMETERS].toArray())
    {
      if (!obj.isObject())
        continue;

      auto param = obj.toObject();
      node.parameters[param[ConfigKeys::KEY].toString()] = maki::Value::fromJson(param[ConfigKeys::VALUE].toObject());
    }
  }

  return node;
}

void PipelineNode::print() const
{
  LOG_INFO("  Node id: {}", id);
  LOG_INFO("  Node actionId: {}", actionId);
}

Result<PipelineEdge> PipelineEdge::fromJson(const QJsonObject& object)
{
  if (!object.contains(ConfigKeys::FROM))
    return Result<PipelineEdge>::Failed("Missing edge from");
  else if (!object.contains(ConfigKeys::TO))
    return Result<PipelineEdge>::Failed("Missing edge to");

  PipelineEdge edge;
  edge.from = object[ConfigKeys::FROM].toString();
  edge.to = object[ConfigKeys::TO].toString();

  return edge;
}

void PipelineEdge::print() const
{
  LOG_INFO("  Edge from: {}", from);
  LOG_INFO("  Edge to: {}", to);
}

Result<PipelineGraph> PipelineGraph::fromJson(const QJsonObject& object)
{
  if (!object.contains(ConfigKeys::ID))
    return Result<PipelineGraph>::Failed("Missing graph id");
  else if (!object.contains(ConfigKeys::VERSION))
    return Result<PipelineGraph>::Failed("Missing graph version");
  else if (!object.contains(ConfigKeys::NAME))
    return Result<PipelineGraph>::Failed("Missing graph name");

  PipelineGraph graph;
  graph.id = object[ConfigKeys::ID].toString();
  graph.name = object[ConfigKeys::NAME].toString();
  graph.version = PluginVersion::fromString(object[ConfigKeys::VERSION].toString());

  if (object.contains(ConfigKeys::NODES))
  {
    for (const auto& node : object[ConfigKeys::NODES].toArray())
    {
      auto result = PipelineNode::fromJson(node.toObject());
      if (!result)
        return Result<PipelineGraph>::Failed(result.ErrorMessage());

      graph.nodes.push_back(result.Value());
    }
  }

  if (object.contains(ConfigKeys::EDGES))
  {
    for (const auto& edge : object[ConfigKeys::EDGES].toArray())
    {
      auto result = PipelineEdge::fromJson(edge.toObject());
      RETURN_ON_FAILURE_AS(result, PipelineGraph);
      graph.edges.push_back(result.Value());
    }
  }
  return graph;
}

Result<PipelineGraph> PipelineGraph::fromJsonFile(const QString& filename)
{
  QFile configFile(filename);

  if (!configFile.open(QFile::ReadOnly))
    return Result<PipelineGraph>::Failed("Failed to open graph file");

  QJsonDocument document = QJsonDocument::fromJson(configFile.readAll());
  configFile.close();

  return PipelineGraph::fromJson(document.object());
}

QJsonObject PipelineGraph::toJson() const
{
  QJsonObject object;

  object[ConfigKeys::VERSION] = version.toString();
  object[ConfigKeys::ID] = id;
  object[ConfigKeys::NAME] = name;

  QJsonArray nodeArray;
  for (const auto& node : nodes)
  {
    QJsonObject nodeObject;
    nodeObject[ConfigKeys::ID] = node.id;
    nodeObject[ConfigKeys::ACTION_ID] = node.actionId;
    QJsonArray params;
    for (const auto& [key, value] : node.parameters)
    {
      QJsonObject param;
      param[ConfigKeys::KEY] = key;
      param[ConfigKeys::VALUE] = value.toJson();
      params.append(param);
    }
    nodeObject[ConfigKeys::PARAMETERS] = params;
    nodeArray.append(nodeObject);
  }

  object[ConfigKeys::NODES] = nodeArray;

  QJsonArray edgeArray;
  for (const auto& edge : edges)
  {
    QJsonObject edgeObject;
    edgeObject[ConfigKeys::FROM] = edge.from;
    edgeObject[ConfigKeys::TO] = edge.to;

    edgeArray.append(edgeObject);
  }

  object[ConfigKeys::EDGES] = edgeArray;

  return object;
}

Result<PipelineGraph> PipelineGraph::fromFlow(const FlowSaveInfo& info)
{
  PipelineGraph graph;
  graph.id = info.getid();
  graph.name = info.getname();

  for (const auto& inode : info.getnodes())
  {
    auto node = std::dynamic_pointer_cast<NodeSaveInfo>(inode);
    PipelineNode pnode;
    pnode.id = node->getid();
    // Node Type is like PluginId::ActionId, so we need to split by :: and get the second part "ActionId"
    pnode.actionId = node->getnodeId().section("::", 1, 1);

    LOG_INFO("Getting action: {}", pnode.actionId);
    for (const auto& property : node->getproperties())
      if (property->getid() == ConfigKeys::NAME)
        pnode.displayName = property->getvalue()->toStringValue();
      else
        pnode.parameters[property->getid()] = *maki::asValue(property->getvalue());

    graph.nodes.append(pnode);
  }

  for (const auto& it : info.gettransitions())
  {
    auto t = std::dynamic_pointer_cast<TransitionSaveInfo>(it);
    PipelineEdge edge;
    edge.from = t->getsrcId();
    edge.to = t->getdstId();
    graph.edges.append(edge);
  }

  return graph;
}

void PipelineGraph::print() const
{
  LOG_INFO("Pipeline id: {}", id);
  LOG_INFO("Pipeline name: {}", name);
  LOG_INFO("Pipeline version: {}", version.toString());
  for (const auto& node : nodes)
    node.print();
  for (const auto& edge : edges)
    edge.print();
}
}  // namespace maki
