#include "maki_to_koda.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QQueue>
#include <QRegularExpression>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <any>
#include <limits>
#include <memory>

#include "ast/ast.h"
#include "keys.h"
#include "koda_emitter.h"
#include "logging.h"
#include "result.h"
#include "string_helpers.h"
#include "types.h"
#include "typing/helpers.h"
#include "typing/type_reference.h"

#define LOG_AND_FAIL(NODE_ID, FLOW_ID, M, ...)                                                        \
  do                                                                                                  \
  {                                                                                                   \
    LOG_ERROR(M, ##__VA_ARGS__);                                                                      \
    mErrorListener->addError(NODE_ID.toStdString(), FLOW_ID.toStdString(), Format(M, ##__VA_ARGS__)); \
    return std::any();                                                                                \
  } while (false)

#define RETURN_FAIL(NODE_ID, FLOW_ID, RET, M, ...)                                                    \
  do                                                                                                  \
  {                                                                                                   \
    mErrorListener->addError(NODE_ID.toStdString(), FLOW_ID.toStdString(), Format(M, ##__VA_ARGS__)); \
    return RET::Failed(M, ##__VA_ARGS__);                                                             \
  } while (false)

namespace koda
{

MakiToKoda::MakiToKoda(const koda::types::TypeRegistry* registry, std::shared_ptr<maki::trace::MappingWriter> mapper)
    : mTypeRegistry(registry)
    , mTraceMapper(mapper)
{
  mErrorListener = std::make_shared<CollectingErrorListener>();
}

std::vector<Error> MakiToKoda::getErrors() const
{
  return mErrorListener->mErrors;
}

koda::System MakiToKoda::getAST() const
{
  return mAST;
}

Result<QString> MakiToKoda::generate(const IDocument* document, QVector<const IParameter*> missionParameters)
{
  mAST = koda::System{};

  if (!document)
    return Result<QString>::Failed("Invalid document provided");

  for (const auto& node : document->getnodes())
  {
    for (const auto& child : node->getchildren())
    {
      auto generated = buildCapability(*child);
      if (!generated)
        return Result<QString>::Failed("Failed to generate capability: {}", generated.ErrorMessage());

      mAST.components.push_back(generated.Value());
    }

    auto taskAny = buildTask(*node, missionParameters);
    if (!taskAny)
      return Result<QString>::Failed("Failed to generate task: " + taskAny.ErrorMessage());

    mAST.components.push_back(taskAny.Value());
  }

  auto contents = KodaEmitter::emitKoda(mAST, mTypeRegistry);
  RETURN_ON_FAILURE_AS(contents, QString);

  return QString::fromStdString(contents.Value());
}

Result<koda::PComponent> MakiToKoda::buildTask(const INode& task, QVector<const IParameter*> missionParameters)
{
  auto c = std::make_shared<koda::Component>();
  c->kind = koda::Component::Kind::Task;
  if (const auto* prop = maki::getProperty("name", task))
  {
    if (prop->toStringValue().toLower() == "task")
      RETURN_FAIL(task.getid(), QString(), Result<koda::PComponent>, "Tasks may not be called 'Task' or 'task'");

    mCurrentTask = prop->toStringValue();
    c->name = format(prop->toStringValue().toLower(), "_");
  }
  else
  {
    RETURN_FAIL(task.getid(), QString(), Result<koda::PComponent>, "Task does not have a name");
  }

  // Get arguments
  for (const auto& cap : task.getchildren())
  {
    const auto* capName = maki::getProperty("name", *cap);
    if (!capName)
      return Result<koda::PComponent>::Failed("Capability does not have a name");

    auto parg = std::make_shared<koda::Argument>();
    parg->kind = koda::Argument::Kind::Req;
    auto formatted = format(capName->toStringValue());
    auto lowerCase = ToLowerCase(formatted, 0, formatted.size());
    parg->a = types::TypeReference::named(formatted);
    parg->b = lowerCase;

    c->args.push_back(parg);
  }

  // Get events
  for (const auto& event : task.getevents())
  {
    auto rosDef = buildRosDef(*event);
    RETURN_ON_FAILURE_AS(rosDef, koda::PComponent);

    auto statement = std::make_shared<koda::Statement>();
    statement->node = rosDef.Value();
    c->statements.push_back(statement);
  }

  // Get mission parameters
  auto varsBlock = std::make_shared<koda::VarsBlock>();
  for (const auto* parameter : missionParameters)
  {
    auto generated = buildVarDef(parameter);
    RETURN_ON_FAILURE_AS(generated, koda::PComponent);
    varsBlock->vars.push_back(generated.Value());
  }

  auto varsStatement = std::make_shared<koda::Statement>();
  varsStatement->node = varsBlock;
  c->statements.push_back(varsStatement);

  // Get flows
  auto strategyBlock = std::make_shared<koda::StrategyBlock>();
  for (const auto& flow : task.getflows())
  {
    auto generated = buildFlowAst(*flow);
    RETURN_ON_FAILURE_AS(generated, koda::PComponent);
    strategyBlock->flows.push_back(generated.Value());
  }

  auto strategyStatement = std::make_shared<koda::Statement>();
  strategyStatement->node = strategyBlock;
  c->statements.push_back(strategyStatement);

  // Each verification canvas contributes a named property to this task.
  if (!task.getverificationproperties().isEmpty())
  {
    auto properties = buildProperties(task, c->name);
    RETURN_ON_FAILURE_AS(properties, koda::PComponent);

    auto statement = std::make_shared<koda::Statement>();
    statement->node = properties.Value();
    c->statements.push_back(statement);
  }

  return c;
}

Result<koda::PPropertiesBlock> MakiToKoda::buildProperties(const INode& task, const std::string& taskName)
{
  auto block = std::make_shared<koda::PropertiesBlock>();
  QSet<QString> names;

  // Each property canvas produces one named statement in the task's properties block.
  for (const auto& flow : task.getverificationproperties())
  {
    if (!flow)
      RETURN_FAIL(task.getid(), QString(), Result<koda::PPropertiesBlock>, "Invalid verification property");

    auto property = buildPropertyAst(*flow, taskName);
    RETURN_ON_FAILURE_AS(property, koda::PPropertiesBlock);

    const auto name = QString::fromStdString(property.Value()->name);
    if (names.contains(name))
      RETURN_FAIL(task.getid(), flow->getid(), Result<koda::PPropertiesBlock>, "Duplicate property name '{}'", name);

    names.insert(name);
    block->properties.push_back(property.Value());
  }

  return block;
}

Result<koda::PPropertyStatement> MakiToKoda::buildPropertyAst(const IFlow& flow, const std::string& taskName)
{
  PropertyGraph graph;
  // Unlike behaviour traversal, a property is an expression graph with a
  // single sink. Index incoming edges once, including those inside scopes.
  graph.nodes = indexFlowNodes(flow);
  for (const auto& transition : flow.gettransitions())
    if (transition)
      graph.incoming[transition->getdstId()].append(transition);

  const INode* result = nullptr;
  for (const auto* node : graph.nodes)
  {
    if (node->getnodeId() != ConfigKeys::RESULT_VERIFICATION_NODE)
      continue;

    if (result)
      RETURN_FAIL(node->getid(), flow.getid(), Result<koda::PPropertyStatement>, "Property has more than one Result node");

    result = node;
  }

  if (!result)
    RETURN_FAIL(flow.getowner(), flow.getid(), Result<koda::PPropertyStatement>, "Property has no Result node");

  const auto name = format(flow.getname().trimmed(), "_");
  static const QRegularExpression identifier("^[a-zA-Z_][a-zA-Z0-9_-]*$");
  if (!identifier.match(QString::fromStdString(name)).hasMatch())
    RETURN_FAIL(result->getid(), flow.getid(), Result<koda::PPropertyStatement>, "Invalid property name '{}'", flow.getname());

  if (graph.incoming.value(result->getid()).size() != 1)
    RETURN_FAIL(result->getid(), flow.getid(), Result<koda::PPropertyStatement>, "Result must have exactly one input");

  // Result is the canvas sink, not a KODA expression.
  auto expression = buildPropertyOperand(flow, *result, "body", graph);
  RETURN_ON_FAILURE_AS(expression, koda::PPropertyStatement);

  auto statement = std::make_shared<koda::PropertyStatement>();
  statement->name = name;
  statement->property = expression.Value();

  // The result node is the MAKI source of this property verdict, not its
  // root operand. Use the exact task name already assigned to the AST.
  if (mTraceMapper)
    mTraceMapper->link("node", result->getid().toStdString(), "property", statement->name, "generated_as", flow.getid().toStdString(), taskName);

  return statement;
}

Result<koda::PPropertyExpr> MakiToKoda::buildPropertyOperand(const IFlow& flow, const INode& node, const QString& port, PropertyGraph& graph)
{
  const auto incoming = graph.incoming.value(node.getid());
  const ITransition* edge = nullptr;

  // Do not infer operands from the position of nodes or the order of edges.
  for (const auto& transition : incoming)
  {
    if (transition->dstPortSubFlow() != port)
      continue;

    if (edge)
      RETURN_FAIL(node.getid(), flow.getid(), Result<koda::PPropertyExpr>, "Multiple expressions connected to property input '{}'", port);

    edge = transition.get();
  }

  if (!edge)
    RETURN_FAIL(node.getid(), flow.getid(), Result<koda::PPropertyExpr>, "Missing property input '{}'", port);

  const auto* source = graph.nodes.value(edge->getsrcId(), nullptr);
  if (!source)
    RETURN_FAIL(node.getid(), flow.getid(), Result<koda::PPropertyExpr>, "Property input '{}' refers to a missing source node", port);

  // The main output of every property expression is named "body".
  if (edge->srcPortSubFlow() != "body")
    RETURN_FAIL(node.getid(), flow.getid(), Result<koda::PPropertyExpr>, "Invalid source port '{}' for property input '{}'", edge->srcPortSubFlow(), port);

  const auto type = node.getnodeId();
  if (type == ConfigKeys::ALWAYS_VERIFICATION_NODE || type == ConfigKeys::NEVER_VERIFICATION_NODE)
  {
    // The scope body must be supplied by a direct child in its SubFlow.
    const auto children = node.getchildren();
    if (std::none_of(children.begin(), children.end(), [source](const auto& child) { return child && child->getid() == source->getid(); }))
      RETURN_FAIL(node.getid(), flow.getid(), Result<koda::PPropertyExpr>, "Scope body must be connected to an expression inside the scope");
  }
  else if (source->getparentId() != node.getparentId())
  {
    RETURN_FAIL(node.getid(), flow.getid(), Result<koda::PPropertyExpr>, "Property input '{}' crosses a scope boundary", port);
  }

  return buildPropertyExpr(flow, *source, graph);
}

Result<koda::PPropertyExpr> MakiToKoda::buildPropertyExpr(const IFlow& flow, const INode& node, PropertyGraph& graph)
{
  using UnaryOp = koda::PropertyExpr::UnaryOp;
  using BinOp = koda::PropertyExpr::BinOp;
  using ObservationOp = koda::PropertyExpr::ObservationOp;

  const auto id = node.getid();
  const auto type = node.getnodeId();

  // Active (not just visited) detects cycles but permits sharing an expression
  // between multiple operators. Completed expressions are memoized per canvas.
  if (graph.active.contains(id))
    RETURN_FAIL(id, flow.getid(), Result<koda::PPropertyExpr>, "Cycle in property expression");

  if (graph.expressions.contains(id))
    return graph.expressions.value(id);

  graph.active.insert(id);

  struct Guard
  {
    QSet<QString>& active;
    QString id;

    ~Guard()
    {
      active.remove(id);
    }
  } guard{graph.active, id};

  auto expression = std::make_shared<koda::PropertyExpr>();
  expression->id = id.toStdString();

  const auto operand = [&](const QString& name) { return buildPropertyOperand(flow, node, name, graph); };
  const auto checkArity = [&](qsizetype expected) -> VoidResult {
    if (graph.incoming.value(id).size() > expected)
      RETURN_FAIL(id, flow.getid(), VoidResult, "Too many inputs for property node '{}'", type);

    return VoidResult();
  };

  static const QHash<QString, UnaryOp> unaryOps{
    {ConfigKeys::ALWAYS_VERIFICATION_NODE, UnaryOp::ALWAYS},         {ConfigKeys::NEVER_VERIFICATION_NODE, UnaryOp::NEVER},
    {ConfigKeys::EVENTUALLY_VERIFICATION_NODE, UnaryOp::EVENTUALLY}, {ConfigKeys::IMMEDIATELY_VERIFICATION_NODE, UnaryOp::NEXT},
    {ConfigKeys::NOT_VERIFICATION_NODE, UnaryOp::NEGATION},
  };

  struct BinaryConfig
  {
    BinOp operation;
    QString lhs;
    QString rhs;
  };

  static const QHash<QString, BinaryConfig> binaryOps{
    {ConfigKeys::AND_VERIFICATION_NODE, {BinOp::CONJUNCTION, "left", "right"}},
    {ConfigKeys::OR_VERIFICATION_NODE, {BinOp::DISJUNCTION, "left", "right"}},
    {ConfigKeys::IMPLIES_VERIFICATION_NODE, {BinOp::IMPLICATION, "premise", "consequence"}},
    {ConfigKeys::UNTIL_VERIFICATION_NODE, {BinOp::UNTIL, "condition", "until"}},
    // Unless is weak until, expanded below just as in CST2AST.
    {ConfigKeys::UNLESS_VERIFICATION_NODE, {BinOp::UNTIL, "condition", "unless"}},
  };

  static const QHash<QString, ObservationOp> observationOps{
    {ConfigKeys::STARTED_VERIFICATION_NODE, ObservationOp::STARTED},     {ConfigKeys::STOPPED_VERIFICATION_NODE, ObservationOp::STOPPED},
    {ConfigKeys::RUNNING_VERIFICATION_NODE, ObservationOp::IS_RUNNING},  {ConfigKeys::REJECTED_VERIFICATION_NODE, ObservationOp::WAS_REJECTED},
    {ConfigKeys::ABORTED_VERIFICATION_NODE, ObservationOp::WAS_ABORTED}, {ConfigKeys::SUCCEEDED_VERIFICATION_NODE, ObservationOp::SUCCEEDED},
    {ConfigKeys::FAILED_VERIFICATION_NODE, ObservationOp::FAILED},
  };

  if (const auto it = unaryOps.constFind(type); it != unaryOps.constEnd())
  {
    RETURN_ON_FAILURE_AS(checkArity(1), koda::PPropertyExpr);
    const auto operation = it.value();
    const auto port = operation == UnaryOp::ALWAYS || operation == UnaryOp::NEVER ? "body" : "operand";
    auto lhs = operand(port);
    RETURN_ON_FAILURE(lhs);

    auto unary = std::make_shared<koda::PropertyExpr::Unary>();
    unary->operation = operation;
    unary->lhs = lhs.Value();
    expression->value = unary;
  }
  else if (const auto it = binaryOps.constFind(type); it != binaryOps.constEnd())
  {
    RETURN_ON_FAILURE_AS(checkArity(2), koda::PPropertyExpr);
    const auto& config = it.value();
    auto lhs = operand(config.lhs);
    RETURN_ON_FAILURE(lhs);
    auto rhs = operand(config.rhs);
    RETURN_ON_FAILURE(rhs);

    auto binary = std::make_shared<koda::PropertyExpr::Binary>();
    binary->operation = config.operation;
    binary->lhs = lhs.Value();
    binary->rhs = rhs.Value();

    if (type == ConfigKeys::UNLESS_VERIFICATION_NODE)
    {
      // P unless Q = (P until Q) or always(P).
      auto until = std::make_shared<koda::PropertyExpr>();
      until->id = expression->id + ":until";
      until->value = binary;

      auto unary = std::make_shared<koda::PropertyExpr::Unary>();
      unary->operation = UnaryOp::ALWAYS;
      unary->lhs = lhs.Value();
      auto always = std::make_shared<koda::PropertyExpr>();
      always->id = expression->id + ":always";
      always->value = unary;

      auto disjunction = std::make_shared<koda::PropertyExpr::Binary>();
      disjunction->operation = BinOp::DISJUNCTION;
      disjunction->lhs = until;
      disjunction->rhs = always;
      expression->value = disjunction;
    }
    else
    {
      expression->value = binary;
    }
  }
  else if (type == ConfigKeys::IF_VERIFICATION_NODE)
  {
    RETURN_ON_FAILURE_AS(checkArity(2), koda::PPropertyExpr);
    auto condition = operand("condition");
    RETURN_ON_FAILURE(condition);
    auto consequence = operand("consequence");
    RETURN_ON_FAILURE(consequence);

    auto conditional = std::make_shared<koda::PropertyExpr::If>();
    conditional->condition = condition.Value();
    conditional->consequence = consequence.Value();
    expression->value = conditional;
  }
  else if (type == ConfigKeys::BETWEEN_VERIFICATION_NODE)
  {
    RETURN_ON_FAILURE_AS(checkArity(3), koda::PPropertyExpr);
    auto start = operand("start");
    RETURN_ON_FAILURE(start);
    auto end = operand("end");
    RETURN_ON_FAILURE(end);
    auto condition = operand("condition");
    RETURN_ON_FAILURE(condition);

    auto between = std::make_shared<koda::PropertyExpr::Between>();
    between->lhs = start.Value();
    between->rhs = end.Value();
    between->consequence = condition.Value();
    expression->value = between;
  }
  else if (const auto it = observationOps.constFind(type); it != observationOps.constEnd())
  {
    RETURN_ON_FAILURE_AS(checkArity(0), koda::PPropertyExpr);
    auto observation = buildPropertyObservation(flow, node, it.value());
    RETURN_ON_FAILURE_AS(observation, koda::PPropertyExpr);
    expression->value = observation.Value();
  }
  else
    RETURN_FAIL(id, flow.getid(), Result<koda::PPropertyExpr>, "Unsupported property node '{}'", type);

  graph.expressions.insert(id, expression);
  return expression;
}

Result<koda::PPropertyObservation> MakiToKoda::buildPropertyObservation(const IFlow& flow, const INode& node, koda::PropertyExpr::ObservationOp operation)
{
  const auto* capability = maki::getProperty(ConfigKeys::CAPABILITY, node);
  if (!capability || !capability->isRecord())
    RETURN_FAIL(node.getid(), flow.getid(), Result<koda::PPropertyObservation>, "Observation has no selected capability");

  const auto record = capability->toRecord();
  const auto component = maki::recordString(record, ConfigKeys::COMPONENT).trimmed();
  const auto event = maki::recordString(record, ConfigKeys::EVENT).trimmed();
  const auto eventFlow = maki::recordString(record, ConfigKeys::FLOW).trimmed();

  if (component.isEmpty() || component == "-")
    RETURN_FAIL(node.getid(), flow.getid(), Result<koda::PPropertyObservation>, "Observation has no selected capability");

  // Use precisely the same receiver naming convention as buildSyncExpr and
  // buildTask. Call arguments and selector IDs are not part of a property ref.
  auto reference = std::make_shared<koda::PropertyExpr::Ref>();
  if (mCurrentTask == component)
  {
    if (eventFlow.isEmpty() || eventFlow == "-")
      RETURN_FAIL(node.getid(), flow.getid(), Result<koda::PPropertyObservation>, "Observation has no selected flow");

    reference->capability = (eventFlow == "main" ? "" : "f") + eventFlow.toStdString();
  }
  else
  {
    reference->capability = format(component);
    reference->capability = ToLowerCase(reference->capability, 0, reference->capability.size());
    if (!event.isEmpty() && event != "-")
      reference->event = event.toStdString();
  }

  auto refExpr = std::make_shared<koda::PropertyExpr>();
  refExpr->id = node.getid().toStdString() + ":ref";
  refExpr->value = reference;

  auto observation = std::make_shared<koda::PropertyExpr::Observation>();
  observation->operation = operation;
  observation->lhs = refExpr;
  return observation;
}

Result<koda::PComponent> MakiToKoda::buildCapability(const INode& capability)
{
  auto c = std::make_shared<koda::Component>();
  c->kind = koda::Component::Kind::Capability;
  const auto* name = maki::getProperty(ConfigKeys::NAME, capability);
  if (!name)
    return Result<koda::PComponent>::Failed("Capability does not have a name");

  c->name = format(name->toStringValue());

  if (const auto* prop = maki::getProperty("calldef", capability))
  {
    auto record = prop->toList();
    if (record.empty())
      return Result<koda::PComponent>::Failed("Call definition is empty: " + c->name);

    auto actions = buildActionDefs(capability, record);
    RETURN_ON_FAILURE_AS(actions, koda::PComponent);
    for (const auto& action : actions.Value())
    {
      auto statement = std::make_shared<koda::Statement>();
      statement->node = action;
      c->statements.push_back(statement);
    }
  }

  std::vector<koda::PVarDef> parameters;
  for (const auto& prop : capability.getproperties())
  {
    if (prop->getid() == "name")
      continue;

    if (prop->getid() == "color")
      continue;

    if (prop->getid() == "calldef")
      continue;

    auto result = buildVarDef(prop.get());
    if (!result)
      return Result<koda::PComponent>::Failed("Failed to create parameter: {}", result.ErrorMessage());

    parameters.push_back(result.Value());
  }

  if (!parameters.empty())
  {
    auto varsBlock = std::make_shared<koda::VarsBlock>();
    varsBlock->vars.insert(varsBlock->vars.end(), parameters.begin(), parameters.end());

    auto varsStatement = std::make_shared<koda::Statement>();
    varsStatement->node = varsBlock;
    c->statements.push_back(varsStatement);
  }

  return c;
}

Result<koda::PVarDef> MakiToKoda::buildVarDef(const IParameter* property)
{
  if (!property)
    return Result<koda::PVarDef>::Failed("Cannot build mission parameter from null property");

  LOG_INFO("Generating var def for: {} {}", property->getname(), property->gettype().toString());
  auto varDef = std::make_shared<koda::VarDef>();
  varDef->name = property->getname().toStdString();
  varDef->varType = property->gettype();

  auto init = buildValueExpr(varDef->varType, maki::asValue(property->getvalue()));
  if (!init.IsSuccess())
    return Result<koda::PVarDef>::Failed("Could not build value for mission parameter '{}': {}", varDef->name, init.ErrorMessage());

  varDef->init = init.Value();

  return varDef;
}

Result<std::vector<koda::PActionDef>> MakiToKoda::buildActionDefs(const INode& node, const maki::ListValue& definition)
{
  std::vector<koda::PActionDef> actions;

  for (size_t i = 0; i < definition.size(); ++i)
  {
    if (definition.at(i).kind() != IValue::Kind::Record)
    {
      LOG_WARNING("Definition of {} in {} is not a record", definition.at(i).toReadable(), node.getnodeId());
      continue;
    }

    const auto item = definition.at(i).toRecord();
    if (!item.contains("type"))
      return Result<std::vector<koda::PActionDef>>::Failed("Definition missing type: {}", definition.at(i).toReadable());
    if (!item.contains("route"))
      return Result<std::vector<koda::PActionDef>>::Failed("Definition missing route: {}", definition.at(i).toReadable());
    if (!item.contains("message"))
      return Result<std::vector<koda::PActionDef>>::Failed("Definition missing message: {}", definition.at(i).toReadable());

    auto callType = item.at("type").toString();
    auto callRoute = item.at("route").toString();
    auto callMessage = item.at("message").toString();

    auto action = std::make_shared<koda::ActionDef>();
    if (callType.trimmed() == "action")
      action->kind = koda::ActionDef::Kind::Action;
    else if (callType.trimmed() == "service")
      action->kind = koda::ActionDef::Kind::Service;
    else if (callType.trimmed() == "topic")
      action->kind = koda::ActionDef::Kind::Topic;
    else
      return Result<std::vector<koda::PActionDef>>::Failed("Unknown action definition type: {}", callType.trimmed().toStdString());

    action->label1 = callRoute.toStdString();
    action->label2 = callMessage.toStdString();
    for (const auto& event : node.getevents())
    {
      if (event->getlinksTo() != static_cast<int>(i))
        continue;

      auto rosDef = buildRosDef(*event);
      RETURN_ON_FAILURE_AS(rosDef, std::vector<koda::PActionDef>);
      action->rosDefs.push_back(rosDef.Value());
    }

    actions.push_back(action);
  }

  return actions;
}

Result<koda::PRosDef> MakiToKoda::buildRosDef(const IFlow& event)
{
  auto def = std::make_shared<koda::RosDef>();
  if (event.gettype() == Types::CallType::TRIGGER)
    def->kind = koda::RosDef::Kind::Trigger;
  else if (event.gettype() == Types::CallType::ABORT)
    def->kind = koda::RosDef::Kind::Abort;
  else if (event.gettype() == Types::CallType::RETURN)
    def->kind = koda::RosDef::Kind::Return;
  else if (event.gettype() == Types::CallType::ERROR)
    def->kind = koda::RosDef::Kind::Error;
  else if (event.gettype() == Types::CallType::IN)
    def->kind = koda::RosDef::Kind::In;
  else if (event.gettype() == Types::CallType::OUT)
    def->kind = koda::RosDef::Kind::Out;
  else
    return Result<koda::PRosDef>::Failed("Unknown call type: {} in {}", (int)event.gettype(), event.getname());

  auto eventDef = std::make_shared<koda::EventDef>();
  eventDef->typeName = event.getreturnType().toString();
  eventDef->name = event.getname().toStdString();

  for (const auto& arg : event.getarguments())
  {
    auto parg = std::make_shared<koda::Argument>();
    parg->kind = koda::Argument::Kind::Plain;
    parg->a = arg->gettype();
    parg->b = arg->getid().toStdString();
    eventDef->args.push_back(parg);
  }

  def->def = eventDef;

  return def;
}

Result<koda::PFlow> MakiToKoda::buildFlowAst(const IFlow& flow)
{
  auto flowName = format(flow.getname());
  const auto* start = findStartNode(flow);
  if (start == nullptr)
    return Result<koda::PFlow>::Failed("Flow has no Koda::Start node");

  // if (flow.getname() == "main")
  // {
  //   const std::string mainStartId = "main_start_id";
  //   // mTraceMapper.link(const std::string& sourceKind, const std::string& sourceId, const std::string& targetKind, const std::string& targetId)
  //   //   mTraceMap->mapAst(mainStartId,
  //   //                     maki::MakiSource{.id = start->getid().toStdString(), .flowId = flow.getid().toStdString(), .kind = maki::MakiElementKind::Node});
  //   // mTraceMap->mapIr(mainStartId, mainStartId);
  //   // mTraceMap->mapEmitter("api", mainStartId);

  //   mTraceMapper.link("node", start->getid().toStdString(), "strategy", mainStartId, "generated_as", flow.getid().toStdString());
  // }

  auto seq = buildSequenceFrom(flow, start, nullptr);
  if (!seq.has_value())
    return Result<koda::PFlow>::Failed("Failed to build first sequence");

  auto pflow = std::make_shared<koda::Flow>();
  if (flowName != "main")
    flowName = "f" + flowName;

  for (const auto& argument : flow.getarguments())
  {
    auto arg = std::make_shared<koda::Argument>();
    arg->kind = koda::Argument::Kind::Plain;
    arg->a = argument->gettype();
    arg->b = argument->getid().toStdString();
    pflow->args.push_back(arg);
  }
  pflow->id = flow.getid().toStdString();
  pflow->name = flowName;
  pflow->strategy = std::any_cast<koda::PStrategy>(seq);

  if (mTraceMapper)
    mTraceMapper->link("flow", flow.getid().toStdString(), "flow", pflow->id, "generated_as", flow.getid().toStdString());

  return pflow;
}

std::any MakiToKoda::buildSequenceFrom(const IFlow& flow, const INode* start, const INode* stop, const INode* scopeOwner)
{
  auto sequence = std::make_shared<koda::Strategy::Seq>();
  const QSet<QString> allowed = scopeOwner ? subtreeIds(*scopeOwner) : QSet<QString>{};
  QSet<QString> visited;
  const INode* current = start;

  const QString stopId = stop ? stop->getid() : QString{};
  while (current && (stopId.isEmpty() || current->getid() != stopId))
  {
    if (scopeOwner && !allowed.contains(current->getid()))
      LOG_AND_FAIL(current->getid(), flow.getid(), "Traversal escaped subflow of '{}' through '{}'", scopeOwner->getid(), current->getid());

    if (visited.contains(current->getid()))
      LOG_AND_FAIL(current->getid(), flow.getid(), "Cycle detected while building Koda AST at node: {}", current->getid());

    visited.insert(current->getid());
    if (isEndNode(*current))
    {
      auto value = std::make_shared<koda::Strategy::Failure>();
      auto node = std::make_shared<koda::Strategy>();
      node->v = value;
      sequence->alts.push_back(node);
      break;
    }

    if (!isStructuralNode(*current))
    {
      auto nodeExpr = buildNodeExpr(flow, *current);
      if (!nodeExpr.has_value())
        LOG_AND_FAIL(current->getid(), flow.getid(), "Could not build non structural node");
      sequence->alts.push_back(std::any_cast<koda::PStrategy>(nodeExpr));
    }

    auto normalSuccessors = sequentialSuccessorsOf(*current, flow);

    // Container-internal transitions belong to their nested body, not the
    // enclosing sequence. Filter descendants at every nesting depth.
    QSet<QString> internalIds;
    collectDescendantIds(*current, internalIds);
    normalSuccessors.removeIf([&](const NodeTransition& successor) { return !successor.node || internalIds.contains(successor.node->getid()); });

    for (const auto& successor : normalSuccessors)
      if (scopeOwner && !allowed.contains(successor.node->getid()))
        LOG_AND_FAIL(current->getid(), flow.getid(), "Transition from '{}' escapes subflow of '{}' to '{}'", current->getid(), scopeOwner->getid(),
                     successor.node->getid());

    if (normalSuccessors.size() > 1)
    {
      const INode* joinNode = nullptr;
      auto joinExpr = buildJoinFromFanOut(flow, *current, normalSuccessors, joinNode, scopeOwner);
      if (!joinExpr.has_value() || !joinNode)
        LOG_AND_FAIL(current->getid(), flow.getid(), "Cannot find a join within the current subflow after '{}'", current->getid());

      const auto joinStrategy = std::any_cast<koda::PStrategy>(joinExpr);
      if (!isNoOpStrategy(joinStrategy))
        sequence->alts.push_back(joinStrategy);

      current = joinNode;  // Process the join normally, then its tail.
      continue;
    }

    current = normalSuccessors.isEmpty() ? nullptr : normalSuccessors.front().node;
  }

  // An empty tail (including joining directly at the owner) is not a
  // strategy. Do not generate an empty Seq just to test its ID later.
  if (sequence->alts.empty())
    return {};
  if (sequence->alts.size() == 1)
    return sequence->alts.front();

  auto node = std::make_shared<koda::Strategy>();
  node->v = sequence;
  return node;
}

std::any MakiToKoda::buildNodeExpr(const IFlow& flow, const INode& node)
{
  std::any result;

  // if (node.getnodeId() == "Koda::Async task")
  //   result = buildAsyncExpr(flow, node);
  if (node.getnodeId() == ConfigKeys::CAPABILITY_CALL_NODE)
    result = buildSyncExpr(flow, node);
  else if (node.getnodeId() == ConfigKeys::FLOW_CALL_NODE)
    result = buildStrategyExpr(flow, node);
  else if (node.getnodeId() == ConfigKeys::FLOW_ABORT_NODE)
    result = buildFlowAbortExpr(flow, node);
  else if (node.getnodeId() == ConfigKeys::WITHIN_NODE)
    result = buildWithinExpr(flow, node);
  else if (node.getnodeId() == ConfigKeys::REPEAT_NODE)
    result = buildRepeatExpr(flow, node);
  else if (node.getnodeId() == ConfigKeys::RETRY_NODE)
    result = buildRetryExpr(flow, node);
  else if (node.getnodeId() == ConfigKeys::CONTINUE_NODE)
    result = buildContinueExpr(flow, node);
  else if (node.getnodeId() == ConfigKeys::SUCCESS_NODE)
    result = buildSuccessExpr(flow, node);
  else if (node.getnodeId() == ConfigKeys::TERMINATE_NODE)
    result = buildTerminateExpr(flow, node);
  else
    LOG_AND_FAIL(node.getid(), flow.getid(), "Unknown expression: {}", node.getnodeId());

  if (auto strategy = std::any_cast<koda::PStrategy>(&result))
  {
    (*strategy)->id = std::format("{}_{}", node.getid(), flow.getid());
    traceNode(flow, node, *strategy);
  }

  return result;
}

void MakiToKoda::traceNode(const IFlow& flow, const INode& node, const koda::PStrategy& strategy)
{
  if (!strategy || !mTraceMapper)
    return;

  const auto nodeId = node.getid().toStdString();
  const auto flowId = flow.getid().toStdString();

  mTraceMapper->link("node", nodeId, "strategy", strategy->id, "generated_as", flowId);
}

std::any MakiToKoda::buildAsyncExpr(const IFlow& flow, const INode& node)
{
  const auto* cap = maki::getProperty("capability", node);
  if (!cap)
    LOG_AND_FAIL(node.getid(), flow.getid(), "AsyncTask component does not have a valid capability");
  if (!cap->isRecord())
    LOG_AND_FAIL(node.getid(), flow.getid(), "AsyncTask component capability does not have a valid format: {}", cap->toReadable());

  const auto record = cap->toRecord();
  if (!record.contains("component"))
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component name missing in async call: {}", cap->toReadable());
  if (!record.at("component").isString())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component name has wrong format in async call: {}", cap->toReadable());
  if (!record.contains("arguments"))
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component arguments missing in async call: {}", cap->toReadable());
  if (!record.at("arguments").isList())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component arguments has wrong format in async call: {}", cap->toReadable());

  auto call = std::make_shared<koda::EventCall>();
  call->name = format(maki::recordString(record, "component"));
  call->name = ToLowerCase(call->name, 0, call->name.size());
  call->args = buildArgumentExpr(maki::recordList(record, "arguments"));
  call->id = std::format("{}::{}", call->name, node.getid());

  auto expr = std::make_shared<koda::Strategy::TaskCall>();
  expr->call = call;

  auto handlers = buildHandlers(flow, node);
  if (handlers.IsSuccess())
    for (const auto& handler : handlers.Value())
      expr->handlers.push_back(handler);

  auto strat = std::make_shared<koda::Strategy>();
  strat->v = expr;
  return strat;
}

std::any MakiToKoda::buildSyncExpr(const IFlow& flow, const INode& node)
{
  const auto* cap = maki::getProperty(ConfigKeys::CAPABILITY, node);
  if (!cap)
    LOG_AND_FAIL(node.getid(), flow.getid(), "SyncTask component does not have a valid capability");
  if (!cap->isRecord())
    LOG_AND_FAIL(node.getid(), flow.getid(), "SyncTask component capability does not have a valid format: {}", cap->toReadable());

  const auto record = cap->toRecord();
  if (!record.contains("component"))
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component name missing in sync call: {}", cap->toReadable());
  if (!record.at("component").isString())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component name has wrong format in sync call: {}", cap->toReadable());

  if (!record.contains("event"))
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component event missing in sync call: {}", cap->toReadable());
  if (!record.at("event").isString())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component event has wrong format in sync call: {}", cap->toReadable());

  if (!record.contains("arguments"))
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component arguments missing in sync call: {}", cap->toReadable());
  if (!record.at("arguments").isList())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Component arguments has wrong format in sync call: {}", cap->toReadable());

  auto call = std::make_shared<koda::EventCall>();
  call->receiver = format(maki::recordString(record, ConfigKeys::COMPONENT));
  call->receiver = ToLowerCase(call->receiver, 0, call->receiver.size());
  call->name = maki::recordString(record, ConfigKeys::EVENT).toStdString();
  call->args = buildArgumentExpr(maki::recordList(record, ConfigKeys::ARGUMENTS));
  call->id = std::format("{}::{}", call->name, node.getid());

  auto expr = std::make_shared<koda::Strategy::TaskCall>();
  expr->call = call;

  auto handlers = buildHandlers(flow, node);
  if (handlers.IsSuccess())
    for (const auto& handler : handlers.Value())
      expr->handlers.push_back(handler);

  auto strat = std::make_shared<koda::Strategy>();
  strat->v = expr;
  return strat;
}

std::any MakiToKoda::buildStrategyExpr(const IFlow& flow, const INode& node)
{
  const auto* cap = maki::getProperty("task", node);
  if (!cap)
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow call does not have a valid task");
  if (!cap->isRecord())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow call task does not have a valid format: {}", cap->toReadable());

  const auto record = cap->toRecord();
  if (!record.contains("flow"))
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow name missing in flow call: {}", cap->toReadable());
  if (!record.at("flow").isString())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow name has wrong format in flow call: {}", cap->toReadable());

  if (!record.contains("arguments"))
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow arguments missing in flow call: {}", cap->toReadable());
  if (!record.at("arguments").isList())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow arguments has wrong format in flow call: {}", cap->toReadable());

  auto call = std::make_shared<koda::EventCall>();
  call->name = "f" + format(maki::recordString(record, "flow"));
  call->args = buildArgumentExpr(maki::recordList(record, "arguments"));
  call->id = std::format("{}::{}", call->name, node.getid());

  auto expr = std::make_shared<koda::Strategy::TaskCall>();
  expr->call = call;

  auto handlers = buildHandlers(flow, node);
  if (handlers.IsSuccess())
    for (const auto& handler : handlers.Value())
      expr->handlers.push_back(handler);

  auto strat = std::make_shared<koda::Strategy>();
  strat->v = expr;
  return strat;
}

std::any MakiToKoda::buildFlowAbortExpr(const IFlow& flow, const INode& node)
{
  const auto* cap = maki::getProperty("task", node);
  if (!cap)
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow abort does not have a valid task");
  if (!cap->isRecord())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow abort task does not have a valid format: {}", cap->toReadable());

  const auto record = cap->toRecord();
  if (!record.contains("flow"))
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow name missing in flow abort: {}", cap->toReadable());
  if (!record.at("flow").isString())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow name has wrong format in flow abort: {}", cap->toReadable());

  if (!record.contains("arguments"))
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow arguments missing in flow abort: {}", cap->toReadable());
  if (!record.at("arguments").isList())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Flow arguments has wrong format in flow abort: {}", cap->toReadable());

  auto call = std::make_shared<koda::EventCall>();
  call->name = "abort";
  call->receiver = "f" + format(maki::recordString(record, "flow"));
  call->receiver = ToLowerCase(call->receiver, 0, call->receiver.size());
  call->id = std::format("{}::{}", call->name, node.getid());

  auto expr = std::make_shared<koda::Strategy::TaskCall>();
  expr->call = call;

  auto strat = std::make_shared<koda::Strategy>();
  strat->v = expr;
  return strat;
}

std::any MakiToKoda::buildWithinExpr(const IFlow& flow, const INode& node)
{
  auto expr = std::make_shared<koda::Strategy::Within>();

  // ==========================================================================
  // Do subflow
  // ==========================================================================
  auto doBody = buildSubFlow(flow, node, "do");
  if (!doBody.has_value())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Within 'do' subflow is empty");

  expr->a = std::any_cast<koda::PStrategy>(doBody);

  // ==========================================================================
  // Else / timeout subflow
  // ==========================================================================
  auto elseBody = buildSubFlow(flow, node, "else");
  if (elseBody.has_value())
    expr->b = std::any_cast<koda::PStrategy>(elseBody);
  // ==========================================================================
  // Timeout
  // ==========================================================================

  const auto* timeout = maki::getProperty("timeout", node);

  if (!timeout)
    LOG_AND_FAIL(node.getid(), flow.getid(), "Within missing timeout property");

  if (!timeout->isInt() && !timeout->isString())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Within timeout property should be an integer");

  expr->seconds = timeout->toInt();

  // ==========================================================================
  // External handlers
  // ==========================================================================

  auto handlers = buildHandlers(flow, node);

  if (handlers.IsSuccess())
    for (const auto& handler : handlers.Value())
      expr->handlers.push_back(handler);

  auto strat = std::make_shared<koda::Strategy>();

  strat->v = expr;

  return strat;
}

std::any MakiToKoda::buildRepeatExpr(const IFlow& flow, const INode& node)
{
  const auto* iterations = maki::getProperty("iterations", node);

  if (!iterations)
    LOG_AND_FAIL(node.getid(), flow.getid(), "Repeat iterations property is missing");
  if (!iterations->isInt() && !iterations->isString())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Repeat iterations property should be an integer");

  const auto* rate = maki::getProperty("rate", node);
  if (!rate)
    LOG_AND_FAIL(node.getid(), flow.getid(), "Repeat rate property is missing");
  if (!rate->isInt() && !rate->isString())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Repeat rate property should be an integer");

  auto expr = std::make_shared<koda::Strategy::Repeat>();
  expr->iterations = iterations->toInt();
  expr->seconds = rate->toInt();

  // --------------------------------------------------------------------------
  // Build the Repeat body from the nodes contained in its "body" subflow.
  // --------------------------------------------------------------------------
  auto body = buildSubFlow(flow, node, "body");
  if (!body.has_value())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Repeat body is empty");

  expr->a = std::any_cast<koda::PStrategy>(body);

  // --------------------------------------------------------------------------
  // Handlers on the Repeat construct itself.
  // --------------------------------------------------------------------------

  auto handlers = buildHandlers(flow, node);
  if (handlers.IsSuccess())
    for (const auto& handler : handlers.Value())
      expr->handlers.push_back(handler);

  auto strat = std::make_shared<koda::Strategy>();
  strat->v = expr;

  return strat;
}

std::any MakiToKoda::buildRetryExpr(const IFlow& flow, const INode& node)
{
  const auto* iterations = maki::getProperty("iterations", node);

  if (!iterations)
    LOG_AND_FAIL(node.getid(), flow.getid(), "Retry iterations property is missing");
  if (!iterations->isInt() && !iterations->isString())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Retry iterations property should be an integer");

  auto expr = std::make_shared<koda::Strategy::Retry>();
  expr->iterations = iterations->toInt();

  // --------------------------------------------------------------------------
  // Build the Repeat body from the nodes contained in its "body" subflow.
  // --------------------------------------------------------------------------
  auto body = buildSubFlow(flow, node, "body");
  if (!body.has_value())
    LOG_AND_FAIL(node.getid(), flow.getid(), "Retry body is empty");

  expr->a = std::any_cast<koda::PStrategy>(body);

  // --------------------------------------------------------------------------
  // Handlers on the Repeat construct itself.
  // -------------------------------------------------------------------------
  auto handlers = buildHandlers(flow, node);
  if (handlers.IsSuccess())
    for (const auto& handler : handlers.Value())
      expr->handlers.push_back(handler);

  auto strat = std::make_shared<koda::Strategy>();
  strat->v = expr;

  return strat;
}

std::any MakiToKoda::buildContinueExpr(const IFlow& flow, const INode& node)
{
  auto expr = std::make_shared<koda::Strategy::Continue>();
  auto strat = std::make_shared<koda::Strategy>();
  strat->v = expr;

  return strat;
}

std::any MakiToKoda::buildSuccessExpr(const IFlow& flow, const INode& node)
{
  auto expr = std::make_shared<koda::Strategy::Success>();
  auto strat = std::make_shared<koda::Strategy>();
  strat->v = expr;

  return strat;
}

std::any MakiToKoda::buildTerminateExpr(const IFlow& flow, const INode& node)
{
  auto expr = std::make_shared<koda::Strategy::Failure>();
  auto strat = std::make_shared<koda::Strategy>();
  strat->v = expr;

  return strat;
}

Result<QList<koda::PStrategyHandler>> MakiToKoda::buildHandlers(const IFlow& flow, const INode& node)
{
  QList<koda::PStrategyHandler> handlers;

  for (const auto& errorStart : errorSuccessorsOf(node, flow))
  {
    auto sequence = buildSequenceFrom(flow, errorStart.node, nullptr);
    if (!sequence.has_value())
      RETURN_FAIL(node.getid(), flow.getid(), Result<QList<koda::PStrategyHandler>>, "Failed to parse error handler");

    auto value = std::make_shared<koda::StrategyHandler>();
    value->kind = koda::StrategyHandler::Kind::OnError;
    value->body = std::any_cast<koda::PStrategy>(sequence);

    handlers.append(value);
  }

  for (const auto& abortStart : abortSuccessorsOf(node, flow))
  {
    auto sequence = buildSequenceFrom(flow, abortStart.node, nullptr);
    if (!sequence.has_value())
      RETURN_FAIL(node.getid(), flow.getid(), Result<QList<koda::PStrategyHandler>>, "Failed to parse abort handler");

    auto value = std::make_shared<koda::StrategyHandler>();
    value->kind = koda::StrategyHandler::Kind::OnAbort;
    value->body = std::any_cast<koda::PStrategy>(sequence);
    handlers.append(value);
  }

  for (const auto& signalStart : signalSuccessorsOf(node, flow))
  {
    auto sequence = buildSequenceFrom(flow, signalStart.node, nullptr);
    if (!sequence.has_value())
      RETURN_FAIL(node.getid(), flow.getid(), Result<QList<koda::PStrategyHandler>>, "Failed to parse signal handler");

    auto value = std::make_shared<koda::StrategyHandler>();
    value->kind = koda::StrategyHandler::Kind::OnEmitter;
    value->body = std::any_cast<koda::PStrategy>(sequence);

    auto emitter = std::make_shared<koda::EventCall>();
    auto event = signalStart.transition->getevent().toStdString();
    auto receiverIndex = event.find_first_of('.');
    emitter->receiver = event.substr(receiverIndex + 1);
    emitter->name = event.substr(0, receiverIndex);
    emitter->id = std::format("{}::{}", emitter->name, node.getid());
    emitter->name = ToLowerCase(emitter->name, 0, emitter->name.size());

    value->emitter = emitter;

    handlers.append(value);
  }

  return handlers;
}

std::shared_ptr<koda::Expr> MakiToKoda::buildExpr(const maki::Value& value)
{
  auto wrapper = std::make_shared<koda::Expr>();
  switch (value.kind())
  {
    case IValue::Kind::Bool:
    {
      auto expr = std::make_shared<koda::Expr::Bool>();
      expr->value = value.toBool();
      wrapper->v = expr;
      break;
    }
    case IValue::Kind::Int:
    {
      auto expr = std::make_shared<koda::Expr::Int>();
      expr->value = value.toInt();
      wrapper->v = expr;
      break;
    }
    case IValue::Kind::Double:
    {
      auto expr = std::make_shared<koda::Expr::Float>();
      expr->value = value.toDouble();
      wrapper->v = expr;
      break;
    }
    case IValue::Kind::StdString:
    case IValue::Kind::QString:
    {
      auto expr = std::make_shared<koda::Expr::Str>();
      expr->value = value.toString().toStdString();
      wrapper->v = expr;
      break;
    }
    case IValue::Kind::List:
    {
      auto expr = std::make_shared<koda::Expr::ListLiteral>();
      for (const auto& item : value.toList())
        expr->fields.push_back(buildExpr(item));
      wrapper->v = expr;
      break;
    }
    case IValue::Kind::Map:
    {
      auto expr = std::make_shared<koda::Expr::MapLiteral>();
      for (const auto& [key, item] : value.toMap())
      {
        auto field = std::make_shared<koda::Expr::MapLiteral::Field>();
        field->key = buildExpr(key);
        field->value = buildExpr(item);
        expr->fields.push_back(field);
      }
      wrapper->v = expr;
      break;
    }
    case IValue::Kind::Record:
    {
      auto expr = std::make_shared<koda::Expr::RecordLiteral>();
      for (const auto& [key, item] : value.toRecord())
      {
        auto field = std::make_shared<koda::Expr::RecordLiteral::Field>();
        field->name = key;
        field->value = buildExpr(item);
        expr->fields.push_back(field);
      }
      wrapper->v = expr;
      break;
    }
    case IValue::Kind::Reference:
    {
      auto expr = std::make_shared<koda::Expr::Id>();
      expr->value = value.toReference().id == Types::INFERRED ? Types::KODA_INFERRED : value.toReference().id;
      wrapper->v = expr;
      break;
    }
    case IValue::Kind::Color:
    default:
    {
      LOG_ERROR("Value not supported in expression: {}", value.toReadable());
      return nullptr;
    }
  }

  return wrapper;
}

std::vector<std::shared_ptr<Expr>> MakiToKoda::buildArgumentExpr(const maki::ListValue& list)
{
  std::vector<std::shared_ptr<Expr>> args = {};
  for (const auto& arg : list)
  {
    auto parg = buildExpr(arg);
    if (parg != nullptr)
      args.push_back(parg);
  }

  return args;
}

std::any MakiToKoda::buildJoinFromFanOut(const IFlow& flow, const INode& splitNode, const QList<NodeTransition>& successors, const INode*& joinNode,
                                         const INode* scopeOwner)
{
  joinNode = findNearestCommonJoin(flow, successors, scopeOwner);
  if (!joinNode)
  {
    LOG_ERROR("Could not find common join after '{}' inside the current subflow", splitNode.getid());
    return {};
  }

  auto join = std::make_shared<koda::Strategy::Join>();
  for (const auto& branchStart : successors)
  {
    if (!branchStart.node)
      return {};

    auto branch = buildSequenceFrom(flow, branchStart.node, joinNode, scopeOwner);
    if (branch.has_value())
      join->alts.push_back(std::any_cast<koda::PStrategy>(branch));
    else
    {
      // Preserve a direct split -> join branch as an empty sequence.
      auto empty = std::make_shared<koda::Strategy>();
      empty->v = std::make_shared<koda::Strategy::Seq>();
      join->alts.push_back(empty);
    }
  }

  // Two (or more) empty routing paths are not a second KODA join.
  // Retain joinNode so the caller can still continue after convergence.
  const bool allEmpty = std::all_of(join->alts.begin(), join->alts.end(), isNoOpStrategy);
  if (allEmpty)
  {
    LOG_DEBUG("Ignoring empty fan-out at '{}' ({} paths, convergence '{}')", splitNode.getid(), successors.size(), joinNode->getid());
    auto noOp = std::make_shared<koda::Strategy>();
    noOp->v = std::make_shared<koda::Strategy::Seq>();
    return noOp;
  }

  auto node = std::make_shared<koda::Strategy>();
  node->v = join;
  return node;
}

const INode* MakiToKoda::findStartNode(const IFlow& flow) const
{
  for (const auto& node : flow.getnodes())
    if (node->getnodeId() == ConfigKeys::START_NODE)
      return node.get();

  return nullptr;
}

const INode* MakiToKoda::findDestination(const QString& dstId, const IFlow& flow) const
{
  return indexFlowNodes(flow).value(dstId, nullptr);
}

QList<NodeTransition> MakiToKoda::sequentialSuccessorsOf(const INode& node, const IFlow& flow) const
{
  return successorsOfKind(node, flow, TransitionKind::Sequential);
}

QList<NodeTransition> MakiToKoda::errorSuccessorsOf(const INode& node, const IFlow& flow) const
{
  return successorsOfKind(node, flow, TransitionKind::Error);
}

QList<NodeTransition> MakiToKoda::abortSuccessorsOf(const INode& node, const IFlow& flow) const
{
  return successorsOfKind(node, flow, TransitionKind::Abort);
}

QList<NodeTransition> MakiToKoda::doSuccessorsOf(const INode& node, const IFlow& flow) const
{
  return successorsOfKind(node, flow, TransitionKind::Do);
}

QList<NodeTransition> MakiToKoda::elseSuccessorsOf(const INode& node, const IFlow& flow) const
{
  return successorsOfKind(node, flow, TransitionKind::Else);
}

QList<NodeTransition> MakiToKoda::signalSuccessorsOf(const INode& node, const IFlow& flow) const
{
  return successorsOfKind(node, flow, TransitionKind::Signal);
}

QList<NodeTransition> MakiToKoda::sequentialPredecessorsOf(const INode& node, const IFlow& flow) const
{
  QList<NodeTransition> result;

  for (const auto& candidate : flow.getnodes())
  {
    for (const auto& transition : flow.gettransitions(candidate->getid()))
    {
      if (!isSequentialTransition(*transition))
        continue;

      if (transition->getdstId() == node.getid())
      {
        result.append({candidate.get(), transition.get()});
        break;
      }
    }
  }

  return result;
}

QSet<QString> MakiToKoda::sequentiallyReachableFrom(const INode& node, const IFlow& flow) const
{
  QSet<QString> visited;
  QQueue<const INode*> queue;

  queue.push_back(&node);

  while (!queue.isEmpty())
  {
    const auto* current = queue.front();
    queue.pop_front();

    if (current == nullptr)
      continue;

    if (visited.contains(current->getid()))
      continue;

    visited.insert(current->getid());

    for (const auto& successor : sequentialSuccessorsOf(*current, flow))
      queue.push_back(successor.node);
  }

  return visited;
}

const INode* MakiToKoda::findNearestCommonJoin(const IFlow& flow, const QList<NodeTransition>& branches, const INode* scopeOwner) const
{
  if (branches.isEmpty())
    return nullptr;

  const auto nodes = indexFlowNodes(flow);
  const QSet<QString> allowed = scopeOwner ? subtreeIds(*scopeOwner) : QSet<QString>{};
  const auto inScope = [&](const QString& id) { return !scopeOwner || allowed.contains(id); };

  // Compute bounded shortest-path distances independently for each branch.
  // Descendant transitions of a composite are not normal outer-flow edges.
  // Reaching the owning node ends the scoped traversal.
  QList<QHash<QString, int>> distances;
  for (const auto& branch : branches)
  {
    if (!branch.node || !inScope(branch.node->getid()))
      return nullptr;

    QHash<QString, int> d;
    QQueue<const INode*> queue;
    d.insert(branch.node->getid(), 0);
    queue.enqueue(branch.node);

    while (!queue.isEmpty())
    {
      const INode* current = queue.dequeue();
      if (scopeOwner && current->getid() == scopeOwner->getid())
        continue;

      QSet<QString> nested;
      collectDescendantIds(*current, nested);
      for (const auto& edge : sequentialSuccessorsOf(*current, flow))
      {
        if (!edge.node || nested.contains(edge.node->getid()) || !inScope(edge.node->getid()))
          continue;
        const auto id = edge.node->getid();
        if (d.contains(id))
          continue;
        d.insert(id, d.value(current->getid()) + 1);
        queue.enqueue(edge.node);
      }
    }
    distances.append(std::move(d));
  }

  // Count actual sequential incoming edges, including edges between nested
  // nodes. Only convergence points qualify as joins; the owner is a possible
  // implicit boundary join when all paths return directly to it.
  QHash<QString, QSet<QString>> incoming;
  for (auto it = nodes.cbegin(); it != nodes.cend(); ++it)
  {
    const auto* source = it.value();
    if (!inScope(it.key()))
      continue;
    QSet<QString> nested;
    collectDescendantIds(*source, nested);
    for (const auto& edge : sequentialSuccessorsOf(*source, flow))
      if (edge.node && !nested.contains(edge.node->getid()) && inScope(edge.node->getid()))
        incoming[edge.node->getid()].insert(source->getid());
  }

  const INode* best = nullptr;
  int bestDistance = std::numeric_limits<int>::max();
  const INode* boundary = nullptr;
  auto ids = nodes.keys();
  std::sort(ids.begin(), ids.end());  // Deterministic output on ties.
  for (const auto& id : ids)
  {
    if (!inScope(id))
      continue;

    const bool isBoundary = scopeOwner && id == scopeOwner->getid();
    if (!isBoundary && incoming.value(id).size() < 2)
      continue;

    int distance = 0;
    bool common = true;
    for (const auto& d : distances)
    {
      if (!d.contains(id))
      {
        common = false;
        break;
      }
      distance = std::max(distance, d.value(id));
    }
    if (!common)
      continue;

    if (isBoundary)
    {
      boundary = scopeOwner;
      continue;  // Prefer a real internal convergence over the owner.
    }
    if (distance < bestDistance)
    {
      best = nodes.value(id);
      bestDistance = distance;
    }
  }
  return best ? best : boundary;
}

int MakiToKoda::maxSequentialDistanceFromBranches(const IFlow& flow, const QList<NodeTransition>& branches, const INode& target) const
{
  int maxDistance = 0;

  for (const auto& branch : branches)
  {
    const int distance = sequentialDistanceBetween(flow, *branch.node, target);

    if (distance < 0)
      return -1;

    maxDistance = std::max(maxDistance, distance);
  }

  return maxDistance;
}

int MakiToKoda::sequentialDistanceBetween(const IFlow& flow, const INode& start, const INode& target) const
{
  struct QueueItem
  {
    const INode* node = nullptr;
    int distance = 0;
  };

  QSet<QString> visited;
  QQueue<QueueItem> queue;

  queue.push_back(QueueItem{&start, 0});

  while (!queue.isEmpty())
  {
    const auto item = queue.front();
    queue.pop_front();

    if (item.node == nullptr)
      continue;

    if (visited.contains(item.node->getid()))
      continue;

    visited.insert(item.node->getid());

    if (item.node->getid() == target.getid())
      return item.distance;

    for (const auto& successor : sequentialSuccessorsOf(*item.node, flow))
      queue.push_back(QueueItem{successor.node, item.distance + 1});
  }

  return -1;
}

bool MakiToKoda::isEndNode(const INode& node) const
{
  return node.getnodeId() == ConfigKeys::TERMINATE_NODE || node.getnodeId() == ConfigKeys::FAILURE_NODE;
}

bool MakiToKoda::isStructuralNode(const INode& node) const
{
  return node.getnodeId() == ConfigKeys::START_NODE || node.getnodeId() == ConfigKeys::SUCCESS_NODE || node.getnodeId() == ConfigKeys::FAILURE_NODE ||
         node.getnodeId() == ConfigKeys::JOIN_NODE;
}

QList<NodeTransition> MakiToKoda::successorsOfKind(const INode& node, const IFlow& flow, TransitionKind kind) const
{
  QList<NodeTransition> result;
  QSet<QString> destinationIds;

  for (const auto& transition : flow.gettransitions(node.getid()))
  {
    if (!transition || transitionKind(*transition) != kind)
      continue;

    const auto* dst = findDestination(transition->getdstId(), flow);
    if (!dst || destinationIds.contains(dst->getid()))
      continue;

    destinationIds.insert(dst->getid());
    result.append(NodeTransition{dst, transition.get()});
  }

  return result;
}

bool MakiToKoda::isSequentialTransition(const ITransition& transition) const
{
  return transitionKind(transition) == TransitionKind::Sequential;
}

bool MakiToKoda::isErrorTransition(const ITransition& transition) const
{
  return transitionKind(transition) == TransitionKind::Error;
}

bool MakiToKoda::isAbortTransition(const ITransition& transition) const
{
  return transitionKind(transition) == TransitionKind::Abort;
}

bool MakiToKoda::isDoTransition(const ITransition& transition) const
{
  return transitionKind(transition) == TransitionKind::Do;
}

bool MakiToKoda::isElseTransition(const ITransition& transition) const
{
  return transitionKind(transition) == TransitionKind::Else;
}

bool MakiToKoda::isSignalTransition(const ITransition& transition) const
{
  return transitionKind(transition) == TransitionKind::Signal;
}

TransitionKind MakiToKoda::transitionKind(const ITransition& transition) const
{
  const auto label = transition.getlabel().trimmed();

  if (label.isEmpty())
    return TransitionKind::Sequential;
  else if (label == "on error")
    return TransitionKind::Error;
  else if (label == "on abort")
    return TransitionKind::Abort;
  else if (label == "do")
    return TransitionKind::Do;
  else if (label == "else")
    return TransitionKind::Else;
  else if (label.contains("on"))
    return TransitionKind::Signal;

  return TransitionKind::Unknown;
}

std::string MakiToKoda::format(QString input, const QString& token) const
{
  return input.replace(" ", token).toStdString();
}

Result<koda::PExpr> MakiToKoda::buildValueExpr(const koda::types::TypeReference& type, const maki::Value* value)
{
  auto wrapper = std::make_shared<koda::Expr>();
  if (type.isPrimitive())
  {
    switch (type.primitiveKind())
    {
      case koda::types::PrimitiveKind::Bool:
      {
        auto expr = std::make_shared<koda::Expr::Bool>();
        expr->value = value->toBoolValue();
        wrapper->v = expr;
        return wrapper;
      }

      case koda::types::PrimitiveKind::Int8:
      case koda::types::PrimitiveKind::Int16:
      case koda::types::PrimitiveKind::Int32:
      case koda::types::PrimitiveKind::Int64:
      case koda::types::PrimitiveKind::UInt8:
      case koda::types::PrimitiveKind::UInt16:
      case koda::types::PrimitiveKind::UInt32:
      case koda::types::PrimitiveKind::UInt64:
      {
        auto expr = std::make_shared<koda::Expr::Int>();
        expr->value = value->toIntValue();
        wrapper->v = expr;
        return wrapper;
      }

      case koda::types::PrimitiveKind::Float32:
      case koda::types::PrimitiveKind::Float64:
      {
        auto expr = std::make_shared<koda::Expr::Float>();
        expr->value = value->toDoubleValue();
        wrapper->v = expr;
        return wrapper;
      }

      case koda::types::PrimitiveKind::String:
      {
        auto expr = std::make_shared<koda::Expr::Str>();
        expr->value = value->toStringValue().toStdString();
        wrapper->v = expr;
        return wrapper;
      }

      default:
        return Result<koda::PExpr>::Failed("Unsupported primitive parameter type '{}'", type.toString());
    }
  }
  else if (type.isList())
  {
    if (!value->isList())
      return Result<koda::PExpr>::Failed("Expected list value for type '{}'", type.toString());

    auto literal = std::make_shared<koda::Expr::ListLiteral>();

    const auto values = value->toListValue();
    const auto elementType = type.elementType();

    for (const auto& item : values)
    {
      auto built = buildValueExpr(elementType, maki::asValue(item.get()));
      if (!built.IsSuccess())
        return Result<koda::PExpr>::Failed("Could not build list element for '{}': {}", type.toString(), built.ErrorMessage());

      literal->fields.push_back(built.Value());
    }

    wrapper->v = literal;
    return wrapper;
  }
  else if (type.isMap())
  {
    if (value->kind() != IValue::Kind::Map)
      return Result<koda::PExpr>::Failed("Expected map value for type '{}'", type.toString());

    auto literal = std::make_shared<koda::Expr::MapLiteral>();

    const auto keyType = type.mapKeyType();
    const auto valueType = type.mapValueType();
    for (const auto& [key, val] : value->toMapValue())
    {
      auto builtKey = buildValueExpr(keyType, maki::asValue(key.get()));
      if (!builtKey.IsSuccess())
        return Result<koda::PExpr>::Failed("Could not build map key for '{}': {}", type.toString(), builtKey.ErrorMessage());

      auto builtValue = buildValueExpr(valueType, maki::asValue(val.get()));
      if (!builtValue.IsSuccess())
        return Result<koda::PExpr>::Failed("Could not build map value for '{}': {}", type.toString(), builtValue.ErrorMessage());

      auto fieldLiteral = std::make_shared<koda::Expr::MapLiteral::Field>();
      fieldLiteral->key = builtKey.Value();
      fieldLiteral->value = builtValue.Value();
      literal->fields.push_back(fieldLiteral);
    }

    wrapper->v = literal;
    return wrapper;
  }
  else if (type.isNamed())
  {
    const auto* definition = mTypeRegistry->resolve(type);
    if (!definition)
      return Result<koda::PExpr>::Failed("Could not resolve type '{}'", type.toString());

    if (definition->isAlias())
    {
      return buildValueExpr(definition->alias().target, value);
    }
    else if (definition->isRecord())
    {
      if (value->kind() != IValue::Kind::Record)
        return Result<koda::PExpr>::Failed("Expected record value for type '{}'", type.toString());

      const auto values = value->toRecordValue();
      auto literal = std::make_shared<koda::Expr::RecordLiteral>();
      for (const auto& field : mTypeRegistry->fieldsOf(definition->name))
      {
        const auto valueIt = values.find(field.name);

        // Allows partial/default initialization, including {}.
        if (valueIt == values.end())
          continue;

        auto built = buildValueExpr(field.type, maki::asValue(valueIt->second.get()));
        if (!built.IsSuccess())
          return Result<koda::PExpr>::Failed("Could not build field '{}.{}': {}", type.toString(), field.name, built.ErrorMessage());

        auto fieldLiteral = std::make_shared<koda::Expr::RecordLiteral::Field>();
        fieldLiteral->name = field.name;
        fieldLiteral->value = built.Value();
        literal->fields.push_back(fieldLiteral);
      }

      wrapper->v = literal;
      return wrapper;
    }
    else if (definition->isEnum())
    {
      if (value->kind() != IValue::Kind::StdString && value->kind() != IValue::Kind::QString)
        return Result<koda::PExpr>::Failed("Expected string-like value for enum '{}'", type.toString());

      auto expr = std::make_shared<koda::Expr::Id>();
      expr->value = value->toStringValue().toStdString();

      wrapper->v = expr;
      return wrapper;
    }

    return Result<koda::PExpr>::Failed("Unsupported named parameter type '{}'", type.toString());
  }

  return Result<koda::PExpr>::Failed("Unsupported parameter type '{}'", type.toString());
}

std::any MakiToKoda::buildSubFlow(const IFlow& flow, const INode& owner, const QString& subFlowId)
{
  // Detect accidental re-entry (the normal per-sequence visited set cannot
  // detect recursion through buildNodeExpr -> buildRepeatExpr -> buildSubFlow).
  const QString key = flow.getid() + ":" + owner.getid() + ":" + subFlowId;
  if (mActiveSubflows.contains(key))
    LOG_AND_FAIL(owner.getid(), flow.getid(), "Recursive entry into subflow '{}' of node '{}'", subFlowId, owner.getid());

  mActiveSubflows.insert(key);

  struct Guard
  {
    QSet<QString>& active;
    QString key;

    ~Guard()
    {
      active.remove(key);
    }
  } guard{mActiveSubflows, key};

  const auto entries = subFlowEntrySuccessorsOf(owner, flow, subFlowId);
  if (entries.isEmpty())
    return {};

  if (entries.size() == 1)
    return buildSequenceFrom(flow, entries.front().node, &owner, &owner);

  const INode* joinNode = nullptr;
  auto parallel = buildJoinFromFanOut(flow, owner, entries, joinNode, &owner);
  if (!parallel.has_value() || !joinNode)
    LOG_AND_FAIL(owner.getid(), flow.getid(), "Failed to build parallel subflow '{}' within node '{}'", subFlowId, owner.getid());

  auto sequence = std::make_shared<koda::Strategy::Seq>();
  const auto parallelStrategy = std::any_cast<koda::PStrategy>(parallel);
  if (!isNoOpStrategy(parallelStrategy))
    sequence->alts.push_back(parallelStrategy);

  // The tail is scoped as well, and may be empty when joining at the owner.
  const auto tail = buildSequenceFrom(flow, joinNode, &owner, &owner);
  if (tail.has_value())
  {
    const auto tailStrategy = std::any_cast<koda::PStrategy>(tail);
    if (!isNoOpStrategy(tailStrategy))
      sequence->alts.push_back(tailStrategy);
  }

  if (sequence->alts.empty())
    return {};
  if (sequence->alts.size() == 1)
    return sequence->alts.front();

  auto result = std::make_shared<koda::Strategy>();
  result->v = sequence;

  return result;
}

QList<NodeTransition> MakiToKoda::subFlowEntrySuccessorsOf(const INode& owner, const IFlow& flow, const QString& subFlowId) const
{
  QList<NodeTransition> entries;
  QSet<QString> children;
  collectDescendantIds(owner, children);
  QSet<QString> added;

  // Select entry transitions by their actual source subflow, even when the
  // owner happens to have exactly one child.
  for (const auto& transition : flow.gettransitions(owner.getid()))
  {
    if (!transition || transition->srcPortSubFlow() != subFlowId)
      continue;

    const auto id = transition->getdstId();
    if (id == owner.getid() || !children.contains(id) || added.contains(id))
      continue;

    if (const auto* destination = findDestination(id, flow))
    {
      entries.append({destination, transition.get()});
      added.insert(id);
    }
  }
  return entries;
}

// The flow stores its top-level nodes, while containers own their nested nodes.
// This index makes graph traversal and lookups independent of nesting depth.
void MakiToKoda::indexNodeTree(const INode& node, QHash<QString, const INode*>& nodes) const
{
  nodes.insert(node.getid(), &node);
  for (const auto& child : node.getchildren())
    if (child)
      indexNodeTree(*child, nodes);
}

QHash<QString, const INode*> MakiToKoda::indexFlowNodes(const IFlow& flow) const
{
  QHash<QString, const INode*> nodes;
  for (const auto& node : flow.getnodes())
    if (node)
      indexNodeTree(*node, nodes);

  return nodes;
}

void MakiToKoda::collectDescendantIds(const INode& owner, QSet<QString>& ids) const
{
  for (const auto& child : owner.getchildren())
  {
    if (!child)
      continue;

    ids.insert(child->getid());
    collectDescendantIds(*child, ids);
  }
}

QSet<QString> MakiToKoda::subtreeIds(const INode& owner) const
{
  QSet<QString> ids{owner.getid()};
  collectDescendantIds(owner, ids);
  return ids;
}

bool MakiToKoda::isNoOpStrategy(const PStrategy& strategy)
{
  if (!strategy)
    return true;

  if (const auto* sequence = std::get_if<std::shared_ptr<Strategy::Seq>>(&strategy->v))
    return !*sequence || std::all_of((*sequence)->alts.begin(), (*sequence)->alts.end(), isNoOpStrategy);

  if (const auto* join = std::get_if<std::shared_ptr<Strategy::Join>>(&strategy->v))
    return !*join || std::all_of((*join)->alts.begin(), (*join)->alts.end(), isNoOpStrategy);

  return false;
}

}  // namespace koda
