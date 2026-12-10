#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "ast/koda_ir.h"
#include "ast/symbol_registry.h"
#include "dezyne_model.h"
#include "result.h"

namespace koda
{
struct CompilerOptions;
}

namespace koda::dezyne
{
class LoweringPass
{
public:
  LoweringPass(Model& model, const SymbolRegistry& symbols, const koda::CompilerOptions& options);
  VoidResult run(const ir::Program& program);

private:
  struct CallUse
  {
    enum class Kind
    {
      Trigger,
      Action,
      Abort,
      Signal,
      Flow,
      FlowAbort
    } kind = Kind::Action;

    koda::SymbolId flow = koda::InvalidSymbol;

    std::string localPort;

    koda::SymbolId receiver = koda::InvalidSymbol;
    koda::SymbolId target = koda::InvalidSymbol;

    std::uint32_t localOrdinal = 0;
    std::uint32_t targetOrdinal = 0;

    std::vector<koda::ir::PExpression> arguments;
    std::vector<std::optional<std::string>> inputSlots;
    std::vector<std::string> outputSlots;

    std::string traceId;

    Span span;

    CallSiteKind toCallSiteKind() const
    {
      switch (kind)
      {
        case CallUse::Kind::Trigger:
          return CallSiteKind::Trigger;
        case CallUse::Kind::Signal:
          return CallSiteKind::Signal;
        case CallUse::Kind::Flow:
          return CallSiteKind::Flow;
        case CallUse::Kind::Abort:
        case CallUse::Kind::FlowAbort:
          return CallSiteKind::Abort;
        default:
        case CallUse::Kind::Action:
          return CallSiteKind::Action;
      }
    }

    static PortProtocol toPortProtocol(Kind kind)
    {
      switch (kind)
      {
        case CallUse::Kind::Abort:
        case CallUse::Kind::FlowAbort:
          return PortProtocol::Abort;
        case CallUse::Kind::Signal:
          return PortProtocol::Signal;
        default:
        case CallUse::Kind::Flow:
        case CallUse::Kind::Trigger:
        case CallUse::Kind::Action:
          return PortProtocol::Action;
      }
    }
  };

  struct ConditionUse
  {
    std::string localPort;
    ir::Expression expression;
    Span span;
  };

  struct PortRef
  {
    std::string instance;
    std::string port;
  };

  struct Connection
  {
    std::string lhs;
    std::string rhs;
    Span span;
    PortProtocol kind = PortProtocol::Action;
  };

  struct FlowState
  {
    SymbolId component = InvalidSymbol;
    koda::SymbolId flow = koda::InvalidSymbol;

    std::uint32_t sequence = 0, join = 0, repeat = 0, within = 0, every = 0, choose = 0, retry = 0;
    std::uint32_t failure = 0, continued = 0, terminate = 0;

    // Handlers
    std::uint32_t abortHandler = 0;
    std::uint32_t abortCall = 0;
    std::uint32_t errorHandler = 0;
    std::uint32_t signalHandler = 0;

    std::uint32_t condition = 0;
    std::uint32_t alarm = 0;
    std::string previous;
    std::set<std::string> imports;
    std::vector<std::string> definitions;
    std::vector<Connection> connections;
    std::vector<CallUse> calls;
    std::vector<ConditionUse> conditions;
    std::vector<std::string> alarms;
    std::map<koda::SymbolId, std::uint32_t> eventOrdinals;
  };

  struct FlowResult
  {
    std::vector<CallUse> calls;
    std::vector<std::string> alarms;
    std::vector<ConditionUse> conditions;
  };

  Model& mModel;
  const SymbolRegistry& mSymbols;
  const koda::CompilerOptions& mOptions;
  // Total number of usages of each callable action event.
  // Key = event symbol, e.g. Drive::to_position or Siren::start.
  std::map<koda::SymbolId, std::uint32_t> mCallCounts;
  std::vector<std::string> mUsedCapabilities;

  // Current ordinal while lowering calls.
  // Also keyed by the event symbol.
  std::map<koda::SymbolId, std::uint32_t> mCallOrdinals;

  // Events that require iaction ports and therefore support multiplicity.
  std::set<koda::SymbolId> mActionEvents;
  std::set<koda::SymbolId> mAbortEvents;

  std::map<koda::SymbolId, FlowResult> mFlows;

  std::map<koda::SymbolId, const ir::Component*> mCapabilities;

  VoidResult lowerCapability(const ir::Component& capability);
  VoidResult lowerTask(const ir::Component& task);
  Result<FlowResult> lowerFlow(const ir::Flow& flow);
  Result<std::string> lowerStrategy(const ir::Flow& flow, const ir::PStrategy& strategy, FlowState& state);
  Result<std::string> lowerExpression(const ir::Flow& flow, const ir::PExpression& expression, FlowState& state);
  Result<std::string> lowerHandler(const ir::Flow& flow, const ir::PHandler& handler, FlowState& state);
  Result<std::string> lowerCall(const ir::Call& call, FlowState& state, bool signal, const std::string& traceId);

  VoidResult createNecessaryArbiter(SymbolId componentId, std::vector<Connection>& connections);

  void countTriggers(const ir::PStrategy& strategy);
  void countHandlerTriggers(const ir::PHandler& handler);
  PortProtocol protocolOfResource(SymbolId componentId, const std::string& resource) const;

  std::string sourceName(koda::SymbolId id) const;
  static std::string lower(std::string value);
  static std::string componentName(const std::string& name);
  static std::string flowName(const std::string& name);
  std::string flowApi(SymbolId flow) const;
  std::string flowAbort(SymbolId flow) const;

  bool usesFlowAbort(SymbolId flow) const;
  bool usesCapabilityAbort(SymbolId receiver) const;

  std::vector<LoweringPass::CallUse> uniqueRequiredPorts(const FlowState& state) const;
  PortRef portFromString(const std::string& ref) const;
  bool isCapabilityUsed(const std::string& capabilityName) const;
};

}  // namespace koda::dezyne
