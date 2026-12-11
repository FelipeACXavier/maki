#include "yasmin_lowering.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <functional>
#include <sstream>
#include <type_traits>
#include <utility>

namespace koda::yasmin
{
namespace
{
std::string cppString(const std::string& value)
{
  std::string out = "\"";
  for (unsigned char c : value)
  {
    switch (c)
    {
      case '\\':
        out += "\\\\";
        break;
      case '"':
        out += "\\\"";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        out += static_cast<char>(c);
        break;
    }
  }
  return out + '"';
}

std::string safeId(const std::string& name)
{
  std::string output;
  for (unsigned char c : name)
    output += std::isalnum(c) ? static_cast<char>(std::tolower(c)) : '_';
  if (output.empty() || std::isdigit(static_cast<unsigned char>(output.front())))
    output.insert(output.begin(), 'k');
  return output;
}

std::string join(const std::vector<std::string>& values, const char* delimiter)
{
  std::string result;
  for (const auto& value : values)
  {
    if (!result.empty())
      result += delimiter;
    result += value;
  }
  return result;
}

std::string field(const std::map<std::string, std::string>& metadata, const char* key)
{
  const auto it = metadata.find(key);
  return it == metadata.end() ? "" : it->second;
}

std::string failContext(const ir::PStrategy& strategy)
{
  return strategy ? std::format("strategy '{}' at {}", strategy->id, strategy->span.toString()) : "null strategy";
}
}  // namespace

Lowering::Lowering(const ir::Program& program, const SymbolRegistry& symbols, const types::TypeRegistry& types)
    : mProgram(program)
    , mSymbols(symbols)
    , mTypeMapper(types)
{
}

const ir::Flow* Lowering::flowById(const ir::Component& task, SymbolId id) const
{
  for (const auto& flow : task.flows)
    if (flow.symbol == id)
      return &flow;
  return nullptr;
}

Result<std::string> Lowering::typeName(const types::TypeReference& type) const
{
  // Reuse the same ROS type mapper as the Dezyne ROS emitter.
  if (const auto mapped = mTypeMapper.cppType(type); mapped && !mapped->empty())
    return *mapped;

  const auto name = type.toString();
  if (name == "bool")
    return std::string("bool");
  if (name == "int" || name == "integer")
    return std::string("int");
  if (name == "real" || name == "float")
    return std::string("double");
  if (name == "string" || name == "bytes")
    return std::string("std::string");

  return type.toString();
  // return Result<std::string>::Failed("YASMIN emitter: no C++ type mapping for '{}'", name);
}

Result<std::string> Lowering::expression(const ir::PExpression& expr, const ir::Component& task, const ir::Flow& activeFlow) const
{
  if (!expr)
    return Result<std::string>::Failed("YASMIN emitter: missing expression");
  if (const auto* v = std::get_if<ir::Expression::Literal>(&expr->value))
  {
    const auto type = v->type.toString();
    return type == "string" || type == "bytes" ? cppString(v->text) : v->text;
  }
  if (const auto* v = std::get_if<ir::Expression::Reference>(&expr->value))
  {
    if (v->symbol == InvalidSymbol)
      return Result<std::string>::Failed("YASMIN emitter: inferred reference without a resolved blackboard slot");

    auto type = typeName(expr->type);
    if (!type.IsSuccess())
      return type;

    for (const auto& variable : task.variables)
      if (variable.symbol == v->symbol && variable.slot)
        return std::format("bb->get<{}>({})", type.Value(), cppString(*variable.slot));

    for (const auto& argument : activeFlow.arguments)
      if (argument.symbol == v->symbol)
        return std::format("bb->get<{}>({})", type.Value(), cppString("arg_" + std::to_string(v->symbol)));

    // Event payload arguments live in the handler-local blackboard. Qualified
    // keys prevent two different events with the same argument name colliding.
    for (const auto& component : mProgram.components)
      for (const auto& action : component.actions)
        for (const auto& event : action.events)
          for (const auto& argument : event.arguments)
            if (argument.symbol == v->symbol)
              return std::format("bb->get<{}>({})", type.Value(), cppString("event_" + std::to_string(v->symbol)));

    return Result<std::string>::Failed("YASMIN emitter: reference symbol {} has no accessible slot", v->symbol);
  }
  if (const auto* v = std::get_if<ir::Expression::Unary>(&expr->value))
  {
    auto nested = expression(v->value, task, activeFlow);
    if (!nested.IsSuccess())
      return nested;
    if (v->op != "!" && v->op != "-")
      return Result<std::string>::Failed("YASMIN emitter: unsupported unary operator '{}'", v->op);
    return "(" + v->op + nested.Value() + ")";
  }
  if (const auto* v = std::get_if<ir::Expression::Binary>(&expr->value))
  {
    auto lhs = expression(v->lhs, task, activeFlow);
    if (!lhs.IsSuccess())
      return lhs;
    auto rhs = expression(v->rhs, task, activeFlow);
    if (!rhs.IsSuccess())
      return rhs;
    const auto op = v->op == "=" ? "==" : v->op;
    static const std::set<std::string> supported = {"==", "!=", "<", ">", "<=", ">=", "+", "-", "*", "/", "&&", "||"};
    if (!supported.contains(op))
      return Result<std::string>::Failed("YASMIN emitter: unsupported binary operator '{}'", v->op);
    return "(" + lhs.Value() + " " + op + " " + rhs.Value() + ")";
  }
  if (const auto* v = std::get_if<ir::Expression::RecordLiteral>(&expr->value))
  {
    // ROS message structs usually have constructors. Instead of aggregate
    // initialization, default construct and assign nested record fields.
    auto cppType = typeName(expr->type);
    if (!cppType.IsSuccess())
      return cppType;
    std::vector<std::string> assignments;
    std::function<VoidResult(const ir::Expression::RecordLiteral&, const std::string&)> flatten;
    flatten = [&](const ir::Expression::RecordLiteral& record, const std::string& path) -> VoidResult {
      for (const auto& member : record.fields)
      {
        if (member.name.empty() || !std::isalpha(static_cast<unsigned char>(member.name.front())) ||
            !std::all_of(member.name.begin(), member.name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; }))
          return VoidResult::Failed("YASMIN emitter: invalid record field name '{}'", member.name);
        if (!member.value)
          return VoidResult::Failed("YASMIN emitter: missing value for record field '{}'", member.name);
        const auto memberPath = path.empty() ? member.name : path + "." + member.name;
        if (const auto* nested = std::get_if<ir::Expression::RecordLiteral>(&member.value->value))
        {
          auto status = flatten(*nested, memberPath);
          if (!status.IsSuccess())
            return status;
        }
        else
        {
          auto value = expression(member.value, task, activeFlow);
          if (!value.IsSuccess())
            return VoidResult::Failed(value.ErrorMessage());
          assignments.push_back("value." + memberPath + " = " + value.Value() + ";");
        }
      }
      return {};
    };
    auto status = flatten(*v, "");
    if (!status.IsSuccess())
      return Result<std::string>::Failed(status.ErrorMessage());
    return std::format("([&]() {{ {} value{{}}; {} return value; }}())", cppType.Value(), join(assignments, " "));
  }
  if (const auto* v = std::get_if<ir::Expression::ListLiteral>(&expr->value))
  {
    auto cppType = typeName(expr->type);
    if (!cppType.IsSuccess())
      return cppType;
    std::vector<std::string> items;
    for (const auto& item : v->fields)
    {
      auto e = expression(item, task, activeFlow);
      if (!e.IsSuccess())
        return e;
      items.push_back(e.Value());
    }
    return cppType.Value() + "{" + join(items, ", ") + "}";
  }
  // Records/maps/calls/data expressions must not be silently changed into '{}'.
  return Result<std::string>::Failed("YASMIN emitter: unsupported expression kind at {}", expr->span.toString());
}

Result<std::string> Lowering::lowerCall(const ir::Call& call, const ir::Component& task, const ir::Flow& activeFlow, std::set<SymbolId>& flowStack) const
{
  (void)flowStack;
  if (call.kind == ir::CallKind::Flow)
  {
    const auto* target = flowById(task, call.target);
    if (!target)
      return Result<std::string>::Failed("YASMIN emitter: unknown flow symbol {}", call.target);
    if (call.arguments.size() != target->arguments.size())
      return Result<std::string>::Failed("YASMIN emitter: flow '{}' argument mismatch; rebuild KODA IR with flow argument serialization", target->name);
    std::vector<std::string> bindings;
    for (std::size_t i = 0; i < call.arguments.size(); ++i)
    {
      const auto& formal = target->arguments[i];
      auto type = typeName(formal.type);
      if (!type.IsSuccess())
        return type;
      auto expr = expression(call.arguments[i], task, activeFlow);
      if (!expr.IsSuccess())
        return expr;
      bindings.push_back(std::format("koda::yasmin_runtime::inputValue<{}>({}, []([[maybe_unused]] const BlackboardPtr& bb) {{ return {}; }})", type.Value(),
                                     cppString("arg_" + std::to_string(formal.symbol)), expr.Value()));
    }
    // One new graph per call-site; no simultaneous state reuse.
    return std::format("std::make_shared<koda::yasmin_runtime::FlowOperation>(make_flow_{}(factory, events), "
                       "std::vector<DataBinding>{{{}}})",
                       target->symbol, join(bindings, ", "));
  }

  if (call.kind != ir::CallKind::CapabilityTrigger && call.kind != ir::CallKind::Event)
    return Result<std::string>::Failed("YASMIN emitter: unsupported call kind");

  const ir::Component* capability = nullptr;
  const ir::Action* action = nullptr;
  const ir::Event* event = nullptr;
  const ir::Event* resultEvent = nullptr;
  for (const auto& component : mProgram.components)
  {
    if (component.kind != ir::ComponentKind::Capability)
      continue;
    for (const auto& candidate : component.actions)
      for (const auto& e : candidate.events)
        if (e.symbol == call.target)
        {
          capability = &component;
          action = &candidate;
          event = &e;
          for (const auto& other : candidate.events)
            if (other.kind == ir::EventKind::Return || other.kind == ir::EventKind::Out)
              resultEvent = &other;
          break;
        }
  }
  if (!capability || !event || !action)
    return Result<std::string>::Failed("YASMIN emitter: no capability event for target symbol {}", call.target);
  if (event->kind != ir::EventKind::Trigger && event->kind != ir::EventKind::In)
    return Result<std::string>::Failed("YASMIN emitter: event '{}' is not a callable trigger/service", event->name);
  const auto* receiver = mSymbols.get(call.receiver);
  if (!receiver)
    return Result<std::string>::Failed("YASMIN emitter: invalid capability receiver {}", call.receiver);
  if (call.arguments.size() > event->arguments.size())
    return Result<std::string>::Failed("YASMIN emitter: too many arguments for '{}'", event->name);

  std::vector<std::string> inputs;
  for (std::size_t i = 0; i < event->arguments.size(); ++i)
  {
    const auto& argument = event->arguments[i];
    const auto slot = i < call.inputSlots.size() ? call.inputSlots[i] : std::nullopt;
    if (slot)
      inputs.push_back(std::format("koda::yasmin_runtime::copySlot({}, {})", cppString(*slot), cppString(argument.name)));
    else
    {
      if (i >= call.arguments.size())
        return Result<std::string>::Failed("YASMIN emitter: missing argument/slot for '{}.{}'", event->name, argument.name);
      auto cppType = typeName(argument.type);
      if (!cppType.IsSuccess())
        return cppType;
      auto value = expression(call.arguments[i], task, activeFlow);
      if (!value.IsSuccess())
        return value;
      inputs.push_back(std::format("koda::yasmin_runtime::inputValue<{}>({}, []([[maybe_unused]] const BlackboardPtr& bb) {{ return {}; }})", cppType.Value(),
                                   cppString(argument.name), value.Value()));
    }
  }

  std::vector<std::string> outputs;
  if (!call.outputSlots.empty())
  {
    if (!resultEvent || resultEvent->arguments.size() != call.outputSlots.size())
      return Result<std::string>::Failed("YASMIN emitter: output event/slot mismatch for '{}'", event->name);
    for (std::size_t i = 0; i < call.outputSlots.size(); ++i)
      outputs.push_back(std::format("koda::yasmin_runtime::copySlot({}, {})", cppString(resultEvent->arguments[i].name), cppString(call.outputSlots[i])));
  }

  // Each factory invocation owns a distinct capability operation instance.
  // The factory can share ROS resources between operations of the same capability.
  const auto& metadata = action->metadata;
  const auto callKind = field(metadata, "call_kind");
  const auto route = field(metadata, "route");
  const auto message = field(metadata, "message");
  const auto request = std::format("OperationRequest{{{}, {}, {}, {}, {}, {}, {}, {}, {}}}", call.receiver, call.target, cppString(receiver->name),
                                   cppString(capability->name), cppString(event->name), cppString(callKind), cppString(route), cppString(message),
                                   event->kind == ir::EventKind::In ? "true" : "false");
  const auto construction = std::format("make_operation(factory, {}, std::vector<DataBinding>{{{}}}, std::vector<DataBinding>{{{}}})", request,
                                        join(inputs, ", "), join(outputs, ", "));
  return construction;
}

Result<std::string> Lowering::lowerStrategy(const ir::PStrategy& strategy, const ir::Component& task, const ir::Flow& activeFlow, std::set<SymbolId>& flowStack) const
{
  if (!strategy)
    return Result<std::string>::Failed("YASMIN emitter: null strategy");
  // Every handler is another IOperation wrapper; signal subscriptions use
  // the resolved (capability-instance, event) symbols from the IR.
  const auto withHandlers = [&](Result<std::string> base,
                                const std::vector<ir::PHandler>& handlers) -> Result<std::string> {
    if (!base.IsSuccess() || handlers.empty()) return base;
    std::string error = "OperationPtr{}";
    std::string abort = "OperationPtr{}";
    std::vector<std::string> signals;
    for (const auto& handler : handlers)
    {
      if (!handler || !handler->body)
        return Result<std::string>::Failed("YASMIN emitter: null handler in {}", failContext(strategy));
      auto body = lowerStrategy(handler->body, task, activeFlow, flowStack);
      if (!body.IsSuccess()) return body;
      if (handler->kind == ir::HandlerKind::Error)
      {
        if (error != "OperationPtr{}")
          return Result<std::string>::Failed("YASMIN emitter: duplicate error handler: {}", failContext(strategy));
        error = body.Value();
      }
      else if (handler->kind == ir::HandlerKind::Abort)
      {
        if (abort != "OperationPtr{}")
          return Result<std::string>::Failed("YASMIN emitter: duplicate abort handler: {}", failContext(strategy));
        abort = body.Value();
      }
      else if (handler->kind == ir::HandlerKind::Emitter || handler->kind == ir::HandlerKind::EmitterContinue)
      {
        if (!handler->emitter || handler->emitter->receiver == InvalidSymbol || handler->emitter->target == InvalidSymbol)
          return Result<std::string>::Failed("YASMIN emitter: unresolved signal in {}", failContext(strategy));
        const auto& call = *handler->emitter;
        const ir::Event* signalEvent = nullptr;
        for (const auto& component : mProgram.components)
          for (const auto& action : component.actions)
            for (const auto& candidate : action.events)
              if (candidate.symbol == call.target)
                signalEvent = &candidate;
        if (!signalEvent)
          return Result<std::string>::Failed("YASMIN emitter: unknown signal symbol {}", call.target);
        if (signalEvent->kind == ir::EventKind::Trigger || signalEvent->kind == ir::EventKind::In)
          return Result<std::string>::Failed("YASMIN emitter: callable event '{}' cannot be used as a signal", signalEvent->name);
        std::vector<std::string> bindings;
        for (const auto& arg : signalEvent->arguments)
        {
          // Expose signal arguments under both the original event field name
          // and a symbol-qualified key. The latter avoids accidental aliasing
          // when multiple events expose identically named arguments.
          bindings.push_back(std::format("koda::yasmin_runtime::copySlot({}, {})",
                                         cppString(arg.name), cppString("event_" + std::to_string(arg.symbol))));
        }
        const auto mode = handler->kind == ir::HandlerKind::EmitterContinue
          ? "koda::yasmin_runtime::MessageMode::ContinuePrimary"
          : "koda::yasmin_runtime::MessageMode::Interrupting";
        signals.push_back(std::format("std::make_shared<koda::yasmin_runtime::MessageHandlerOperation>("
                                      "{{PRIMARY}}, {}, events, koda::yasmin_runtime::EventKey{{{}u, {}u}}, {}, "
                                      "std::vector<DataBinding>{{{}}})",
                                      body.Value(), call.receiver, call.target, mode, join(bindings, ", ")));
      }
      else
        return Result<std::string>::Failed("YASMIN emitter: unsupported handler in {}", failContext(strategy));
    }
    std::string wrapped = base.Value();
    if (error != "OperationPtr{}" || abort != "OperationPtr{}")
      wrapped = std::format("std::make_shared<koda::yasmin_runtime::HandlerOperation>({}, {}, {})", wrapped, error, abort);
    for (const auto& signal : signals)
    {
      auto use = signal;
      const auto pos = use.find("{PRIMARY}");
      if (pos != std::string::npos) use.replace(pos, sizeof("{PRIMARY}") - 1, wrapped);
      wrapped = std::move(use);
    }
    return wrapped;
  };
  if (const auto* v = std::get_if<ir::Strategy::Sequence>(&strategy->value))
  {
    std::vector<std::string> children;
    for (const auto& item : v->items)
    {
      auto child = lowerStrategy(item, task, activeFlow, flowStack);
      if (!child.IsSuccess())
        return child;
      children.push_back(child.Value());
    }
    return std::format("std::make_shared<koda::yasmin_runtime::SequenceOperation>(std::vector<OperationPtr>{{{}}})",
                       join(children, ", "));
  }
  if (const auto* v = std::get_if<ir::Strategy::Join>(&strategy->value))
  {
    std::vector<std::string> children;
    for (const auto& item : v->items)
    {
      auto child = lowerStrategy(item, task, activeFlow, flowStack);
      if (!child.IsSuccess()) return child;
      children.push_back(child.Value());
    }
    if (children.empty())
      return Result<std::string>::Failed("YASMIN emitter: join requires at least one branch: {}", failContext(strategy));
    return std::format("std::make_shared<koda::yasmin_runtime::ParallelOperation>(std::vector<OperationPtr>{{{}}})",
                       join(children, ", "));
  }
  if (const auto* v = std::get_if<ir::Strategy::Choose>(&strategy->value))
  {
    std::vector<std::string> choices;
    std::string otherwise = "OperationPtr{}";
    bool hasOtherwise = false;
    for (const auto& item : v->options)
    {
      auto child = lowerStrategy(item.strategy, task, activeFlow, flowStack);
      if (!child.IsSuccess())
        return child;
      if (!item.condition)
      {
        if (hasOtherwise)
          return Result<std::string>::Failed("YASMIN emitter: multiple otherwise branches");
        otherwise = child.Value();
        hasOtherwise = true;
      }
      else
      {
        if (hasOtherwise)
          return Result<std::string>::Failed("YASMIN emitter: otherwise must be last");
        auto guard = expression(item.condition, task, activeFlow);
        if (!guard.IsSuccess())
          return guard;
        choices.push_back(
          std::format("OperationChoiceBranch{{[]([[maybe_unused]] const BlackboardPtr& bb) {{ return static_cast<bool>({}); }}, {}}}", guard.Value(), child.Value()));
      }
    }
    return std::format("std::make_shared<koda::yasmin_runtime::ChoiceOperation>(std::vector<OperationChoiceBranch>{{{}}}, {})",
                       join(choices, ", "), otherwise);
  }
  if (const auto* v = std::get_if<ir::Strategy::Call>(&strategy->value))
  {
    return withHandlers(lowerCall(v->call, task, activeFlow, flowStack), v->handlers);
  }
  if (const auto* v = std::get_if<ir::Strategy::Retry>(&strategy->value))
  {
    if (v->iterations <= 0)
      return Result<std::string>::Failed("YASMIN emitter: retry 0 is not defined");
    auto body = lowerStrategy(v->body, task, activeFlow, flowStack);
    if (!body.IsSuccess())
      return body;
    return withHandlers(std::format("std::make_shared<koda::yasmin_runtime::RetryOperation>({}, {}u)", body.Value(), v->iterations), v->handlers);
  }
  if (const auto* v = std::get_if<ir::Strategy::Repeat>(&strategy->value))
  {
    if (v->iterations < 0 || v->seconds < 0)
      return Result<std::string>::Failed("YASMIN emitter: invalid repeat count/period");
    auto body = lowerStrategy(v->body, task, activeFlow, flowStack);
    if (!body.IsSuccess())
      return body;
    return withHandlers(std::format("std::make_shared<koda::yasmin_runtime::RepeatOperation>({}, {}u, std::chrono::seconds({}))", body.Value(), v->iterations, v->seconds), v->handlers);
  }
  if (const auto* v = std::get_if<ir::Strategy::Within>(&strategy->value))
  {
    if (v->seconds < 0)
      return Result<std::string>::Failed("YASMIN emitter: negative deadline");
    auto body = lowerStrategy(v->body, task, activeFlow, flowStack);
    if (!body.IsSuccess())
      return body;
    auto fallback = lowerStrategy(v->fallback, task, activeFlow, flowStack);
    if (!fallback.IsSuccess())
      return fallback;
    return withHandlers(std::format("std::make_shared<koda::yasmin_runtime::WithinOperation>({}, {}, std::chrono::seconds({}))", body.Value(), fallback.Value(), v->seconds), v->handlers);
  }
  if (std::holds_alternative<ir::Strategy::End>(strategy->value))
  {
    return std::string("std::make_shared<koda::yasmin_runtime::OutcomeOperation>(koda::yasmin_runtime::Terminal::Terminate)");
  }
  if (std::holds_alternative<ir::Strategy::Failure>(strategy->value))
  {
    return std::string("std::make_shared<koda::yasmin_runtime::OutcomeOperation>(koda::yasmin_runtime::Terminal::Fail)");
  }
  return Result<std::string>::Failed("YASMIN emitter: unsupported control construct (join/either/continue/handlers): {}", failContext(strategy));
}

Result<std::string> Lowering::lowerTask(const ir::Component& task) const
{
  if (task.flows.empty())
    return Result<std::string>::Failed("YASMIN emitter: task '{}' has no flows", task.name);
  std::vector<std::string> functions;
  std::vector<std::string> prototypes;
  std::set<SymbolId> flowStack;
  const auto* main = static_cast<const ir::Flow*>(nullptr);
  for (const auto& flow : task.flows)
  {
    if (flow.name == "main")
      main = &flow;
    auto state = lowerStrategy(flow.strategy, task, flow, flowStack);
    if (!state.IsSuccess())
      return Result<std::string>::Failed("YASMIN emitter, task '{}' flow '{}': {}", task.name, flow.name, state.ErrorMessage());
    prototypes.push_back(std::format("OperationPtr make_flow_{}(const OperationFactory& factory, const std::shared_ptr<koda::yasmin_runtime::MessageEventBus>& events);", flow.symbol));
    functions.push_back(std::format("OperationPtr make_flow_{}(const OperationFactory& factory, const std::shared_ptr<koda::yasmin_runtime::MessageEventBus>& events) {{\n  return {};\n}}\n", flow.symbol, state.Value()));
  }
  if (!main)
    return Result<std::string>::Failed("YASMIN emitter: task '{}' has no main flow", task.name);
  if (!main->arguments.empty())
    return Result<std::string>::Failed("YASMIN emitter: entry flow 'main' cannot need arguments");

  std::vector<std::string> initialize;
  for (const auto& variable : task.variables)
  {
    if (!variable.initial || !variable.slot)
      continue;
    auto type = typeName(variable.type);
    if (!type.IsSuccess())
      return type;
    auto value = expression(variable.initial, task, *main);
    if (!value.IsSuccess())
      return value;
    initialize.push_back(std::format("  bb->set<{}>({}, {});", type.Value(), cppString(*variable.slot), value.Value()));
  }

  // Expose the exact event keys the capability adapters must publish. They
  // come from the same resolved IR used by the signal-handler lowering.
  std::set<std::pair<SymbolId, SymbolId>> usedSignals;
  std::function<void(const ir::PStrategy&)> visit;
  visit = [&](const ir::PStrategy& node) {
    if (!node) return;
    auto handlers = [&](const std::vector<ir::PHandler>& list) {
      for (const auto& handler : list)
      {
        if (!handler) continue;
        if ((handler->kind == ir::HandlerKind::Emitter || handler->kind == ir::HandlerKind::EmitterContinue) && handler->emitter)
          usedSignals.insert({handler->emitter->receiver, handler->emitter->target});
        visit(handler->body);
      }
    };
    std::visit([&](const auto& value) {
      using T = std::decay_t<decltype(value)>;
      if constexpr (std::is_same_v<T, ir::Strategy::Sequence> || std::is_same_v<T, ir::Strategy::Join> || std::is_same_v<T, ir::Strategy::Either>)
      {
        for (const auto& child : value.items) visit(child);
      }
      else if constexpr (std::is_same_v<T, ir::Strategy::Choose>)
      {
        for (const auto& option : value.options) visit(option.strategy);
      }
      else if constexpr (std::is_same_v<T, ir::Strategy::Call>) handlers(value.handlers);
      else if constexpr (std::is_same_v<T, ir::Strategy::Repeat> || std::is_same_v<T, ir::Strategy::Retry>)
      {
        visit(value.body);
        handlers(value.handlers);
      }
      else if constexpr (std::is_same_v<T, ir::Strategy::Within>)
      {
        visit(value.body);
        visit(value.fallback);
        handlers(value.handlers);
      }
    }, node->value);
  };
  for (const auto& flow : task.flows) visit(flow.strategy);
  std::vector<std::string> signalDescriptors;
  for (const auto& [receiverId, eventId] : usedSignals)
  {
    const auto* receiver = mSymbols.get(receiverId);
    const auto* event = mSymbols.get(eventId);
    if (!receiver || !event)
      return Result<std::string>::Failed("YASMIN emitter: message event has unresolved symbol key {}:{}", receiverId, eventId);
    signalDescriptors.push_back(std::format("MessageEventDescriptor{{{{{}u, {}u}}, {}, {}}}", receiverId, eventId,
                                            cppString(receiver->name), cppString(event->name)));
  }

  std::ostringstream result;
  result << "#include \"koda_generated/mission.hpp\"\n"
         << "#include \"koda_generated/user_types.hpp\"\n"
         << "#include <chrono>\n#include <stdexcept>\n#include <vector>\n"
         << "#include \"koda_yasmin/bound_operation.h\"\n"
         << "#include \"koda_yasmin/data_binding.h\"\n"
         << "#include \"koda_yasmin/composite_operations.h\"\n"
          << "#include \"koda_yasmin/parallel_operation.h\"\n"
          << "#include \"koda_yasmin/handler_operation.h\"\n"
         << "#include \"koda_yasmin/message_handler_operation.h\"\n"
         << "namespace koda_generated {\n"
         << "using koda::yasmin_runtime::BlackboardPtr;\n"
         << "using koda::yasmin_runtime::OperationPtr;\n"
         << "using koda::yasmin_runtime::DataBinding;\n"
         << "using koda::yasmin_runtime::OperationChoiceBranch;\n"
         << "namespace {\n"
         << "OperationPtr make_operation(\n"
         << "    const OperationFactory& factory, const OperationRequest& request,\n"
         << "    std::vector<DataBinding> inputs, std::vector<DataBinding> outputs) {\n"
         << "  auto op = factory(request);\n"
         << "  if (!op) throw std::runtime_error(\"Missing capability implementation for \" + request.receiverName + \".\" + request.eventName);\n"
         << "  if (request.isService != (op->kind() == koda::yasmin_runtime::OperationKind::SyncService))\n"
         << "    throw std::runtime_error(\"Capability operation kind mismatch for \" + request.receiverName + \".\" + request.eventName);\n"
         << "  auto bound = std::make_shared<koda::yasmin_runtime::BoundOperation>(\n"
         << "      std::move(op), std::move(inputs), std::move(outputs));\n"
         << "  return bound;\n"
         << "}\n"
         << join(prototypes, "\n") << "\n"
         << join(functions, "\n") << "} // namespace\n"
         << "std::shared_ptr<yasmin::State> build_mission(const OperationFactory& factory, const std::shared_ptr<koda::yasmin_runtime::MessageEventBus>& events) {\n"
         << "  if (!events) throw std::invalid_argument(\"KODA message bus required\");\n"
         << "  return std::make_shared<koda::yasmin_runtime::LifecycleState>(make_flow_" << main->symbol << "(factory, events));\n}\n"
         << "std::vector<MessageEventDescriptor> message_event_descriptors() {\n  return {" << join(signalDescriptors, ", ") << "};\n}\n"
         << "void initialize_mission(const BlackboardPtr& bb) {\n"
         << join(initialize, "\n") << "\n}\n"
         << "} // namespace koda_generated\n";
  return result.str();
}

VoidResult Lowering::run(std::vector<GeneratedFile>& files) const
{
  files.clear();
  std::set<std::string> used;
  for (const auto& task : mProgram.components)
  {
    if (task.kind != ir::ComponentKind::Task)
      continue;
    auto content = lowerTask(task);
    if (!content.IsSuccess())
      return VoidResult::Failed(content.ErrorMessage());

    const auto package = "koda_yasmin_" + safeId(task.name);
    if (!used.insert(package).second)
      return VoidResult::Failed("YASMIN emitter: output package collision for '{}'", task.name);
    const auto root = std::filesystem::path(package);
    const auto add = [&](std::filesystem::path path, std::string source) { files.push_back({root / std::move(path), std::move(source)}); };
    add("src/mission.cpp", content.Value());
    add("include/koda_generated/mission.hpp", R"HDR(#pragma once
#include <functional>
#include <memory>
#include <string>
#include <cstdint>
#include <vector>
#include <yasmin/state.hpp>
#include "koda_yasmin/operation.h"
#include "koda_yasmin/message_event_bus.h"

namespace koda_generated {
struct OperationRequest {
  std::uint32_t receiver = 0;
  std::uint32_t target = 0;
  std::string receiverName;
  std::string capabilityName;
  std::string eventName;
  std::string transport;
  std::string route;
  std::string messageType;
  bool isService = false;
};
using OperationFactory = std::function<std::shared_ptr<koda::yasmin_runtime::IOperation>(const OperationRequest&)>;
struct MessageEventDescriptor {
  koda::yasmin_runtime::EventKey key;
  std::string receiverName;
  std::string eventName;
};
// Published event IDs, including handlers nested inside other control bodies.
std::vector<MessageEventDescriptor> message_event_descriptors();
std::shared_ptr<yasmin::State> build_mission(const OperationFactory& factory,
    const std::shared_ptr<koda::yasmin_runtime::MessageEventBus>& events);
void initialize_mission(const yasmin::Blackboard::SharedPtr& blackboard);
}  // namespace koda_generated
)HDR");
    add("include/koda_generated/user_types.hpp", "#pragma once\n// Add the required generated ROS/record type headers here.\n");
    add("src/main.cpp", R"SRC(#include <exception>
#include <iostream>
#include <memory>
#include <thread>
#include <rclcpp/rclcpp.hpp>
#include <rclcpp/executors/multi_threaded_executor.hpp>
#include "koda_generated/mission.hpp"
#include "koda_generated/registry.hpp"

int main(int argc, char** argv) {
  rclcpp::init(argc, argv);
  int status = 1;
  std::shared_ptr<rclcpp::executors::MultiThreadedExecutor> executor;
  std::shared_ptr<rclcpp::Node> node;
  std::shared_ptr<koda_generated::CapabilityRegistry> registry;
  std::shared_ptr<yasmin::State> graph;
  std::thread spinThread;
  try {
    node = std::make_shared<rclcpp::Node>("koda_yasmin_orchestrator");
    executor = std::make_shared<rclcpp::executors::MultiThreadedExecutor>();
    executor->add_node(node);
    spinThread = std::thread([executor] { executor->spin(); });

    auto events = std::make_shared<koda::yasmin_runtime::MessageEventBus>();
    registry = std::make_shared<koda_generated::CapabilityRegistry>();
    koda_generated::register_capabilities(*registry, node, events);
    graph = koda_generated::build_mission([registry](const auto& request) {
      return registry->create(request);
    }, events);
    auto bb = std::make_shared<yasmin::Blackboard>();
    koda_generated::initialize_mission(bb);
    const auto outcome = (*graph)(bb);
    std::cout << "KODA mission outcome: " << outcome << '\n';
    status = (outcome == koda::yasmin_runtime::outcomes::Next ||
              outcome == koda::yasmin_runtime::outcomes::Terminated) ? 0 : 1;
  } catch (const std::exception& e) {
    std::cerr << "KODA mission failed: " << e.what() << '\n';
  }
  if (executor) executor->cancel();
  if (spinThread.joinable()) spinThread.join();
  graph.reset();
  registry.reset();
  node.reset();
  rclcpp::shutdown();
  return status;
}
)SRC");
    add("include/koda_generated/registry.hpp", R"HDR(#pragma once
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <rclcpp/rclcpp.hpp>
#include "koda_generated/mission.hpp"

namespace koda_generated {
class CapabilityRegistry {
public:
  using Creator = OperationFactory;
  void register_factory(const std::string& capabilityName, Creator factory) {
    mFactories[capabilityName] = std::move(factory);
  }
  std::shared_ptr<koda::yasmin_runtime::IOperation> create(const OperationRequest& request) const {
    const auto it = mFactories.find(request.capabilityName);
    return it == mFactories.end() ? nullptr : it->second(request);
  }
private:
  std::map<std::string, Creator> mFactories;
};
// Capability adapters publish events to the shared bus with EventKey IDs
// from the generated KODA IR. They must snapshot callback arguments.
void register_capabilities(CapabilityRegistry& registry, const rclcpp::Node::SharedPtr& node,
    const std::shared_ptr<koda::yasmin_runtime::MessageEventBus>& events);
}  // namespace koda_generated
)HDR");
    add("src/capabilities.cpp", R"SRC(#include "koda_generated/registry.hpp"
namespace koda_generated {
void register_capabilities(CapabilityRegistry& registry, const rclcpp::Node::SharedPtr& node,
                           const std::shared_ptr<koda::yasmin_runtime::MessageEventBus>& events) {
  // `message_event_descriptors()` lists the (receiver,event) pairs that ROS
  // subscription callbacks must publish. Example for a message field:

  //   auto data = std::make_shared<yasmin::Blackboard>();

  //   data->set<int>("value", rosMessage.value);

  //   events->publish({descriptor.key, data});

  // Plug in one generator per capability. Each factory creates a distinct
  // IOperation per KODA call site, while shared ROS clients belong to the
  // capability owner. Missing bindings fail explicitly when building a mission.
  (void)registry;
  (void)node;
  (void)events;
}
}  // namespace koda_generated
)SRC");
    add("CMakeLists.txt", std::format(R"CMAKE(cmake_minimum_required(VERSION 3.16)
project({} LANGUAGES CXX)
find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(yasmin REQUIRED)
find_package(koda_yasmin_runtime REQUIRED)
find_package(Threads REQUIRED)
add_executable(${{PROJECT_NAME}} src/mission.cpp src/main.cpp src/capabilities.cpp)
target_compile_features(${{PROJECT_NAME}} PRIVATE cxx_std_20)
target_include_directories(${{PROJECT_NAME}} PRIVATE include)
target_link_libraries(${{PROJECT_NAME}} Threads::Threads)
ament_target_dependencies(${{PROJECT_NAME}} rclcpp yasmin koda_yasmin_runtime)
install(TARGETS ${{PROJECT_NAME}} DESTINATION lib/${{PROJECT_NAME}})
ament_package()
)CMAKE",
                                      package));
    add("package.xml", std::format(R"XML(<?xml version="1.0"?>
<package format="3"><name>{}</name><version>0.1.0</version>
<description>Generated KODA mission using the YASMIN runtime</description>
<maintainer email="maintainer@example.org">MAKI developers</maintainer>
<license>Apache-2.0</license>
<buildtool_depend>ament_cmake</buildtool_depend>
<depend>rclcpp</depend><depend>yasmin</depend><depend>koda_yasmin_runtime</depend>
<export><build_type>ament_cmake</build_type></export></package>
)XML",
                                   package));
    add("README.md", std::format(R"DOC(# Generated KODA YASMIN mission: {}

This package builds an actual YASMIN state graph, but ROS capability implementations
must be supplied by registering `IOperation` factories in `src/capabilities.cpp`.
The generated factory contract includes receiver/target IDs, action metadata,
and transport type. A capability generator may create one IOperation per action
and share ROS clients in a capability-owned object.

The runtime package `koda_yasmin_runtime` must be available in the colcon workspace.

This backend supports joins and error/abort/message handler wrappers. Capability
implementations must publish KODA signal notifications to the shared MessageEventBus
using the resolved receiver/event symbols. Message payloads use the event's
argument names as keys; the handler receives a local snapshot with event_<symbol>
keys for each field. No ROS subscriber can be generated without knowing the
capability-specific ROS transport. Unsupported constructs include either,
unsupported expressions, and missing flow-argument IR. Loop and deadline bodies can
contain arbitrary supported nested constructs. A real ROS 2 / YASMIN
build and end-to-end conformance tests are still required. No verification-transfer
claim should be made until behavioral observations are compared.
)DOC",
                                 task.name));
  }
  return {};
}
}  // namespace koda::yasmin
