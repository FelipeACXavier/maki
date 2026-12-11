#pragma once

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "ast/koda_ir.h"
#include "ast/symbol_registry.h"
#include "result.h"
#include "typing/ros_data_mapper.h"

namespace koda::yasmin
{
struct GeneratedFile
{
  std::filesystem::path path;
  std::string contents;
};

// Pure IR -> C++ generation. No dependency on Dezyne, ROS runtime or Qt.
class Lowering
{
public:
  Lowering(const ir::Program& program, const SymbolRegistry& symbols,
           const types::TypeRegistry& types);
  VoidResult run(std::vector<GeneratedFile>& files) const;

private:
  Result<std::string> lowerStrategy(const ir::PStrategy& strategy, const ir::Component& task,
                                    const ir::Flow& activeFlow, std::set<SymbolId>& flowStack) const;
  Result<std::string> lowerCall(const ir::Call& call, const ir::Component& task,
                                const ir::Flow& activeFlow, std::set<SymbolId>& flowStack) const;
  Result<std::string> expression(const ir::PExpression& expr, const ir::Component& task,
                                 const ir::Flow& activeFlow) const;
  Result<std::string> typeName(const types::TypeReference& type) const;
  Result<std::string> lowerTask(const ir::Component& task) const;
  const ir::Flow* flowById(const ir::Component& task, SymbolId id) const;

  const ir::Program& mProgram;
  const SymbolRegistry& mSymbols;
  koda::ros::RosDatatypeMapper mTypeMapper;
};
}  // namespace koda::yasmin
