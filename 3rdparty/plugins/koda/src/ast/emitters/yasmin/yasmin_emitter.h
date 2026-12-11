#pragma once

#include <string>
#include <vector>

#include "ast/emitters/emitter.h"

namespace koda
{
class YasminEmitter final : public Emitter
{
public:
  std::string id() const override;
  VoidResult generate(const ir::Program& program, const SymbolRegistry& symbols,
                      const types::TypeRegistry& registry, const CompilerOptions& options) override;
  const std::vector<std::string>& generatedFiles() const override;

private:
  std::vector<std::string> mGeneratedFiles;
};
}  // namespace koda
