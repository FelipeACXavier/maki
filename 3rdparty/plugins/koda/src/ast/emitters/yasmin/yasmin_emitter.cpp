#include "yasmin_emitter.h"

#include <filesystem>
#include <fstream>

#include "ast/koda_compiler.h"
#include "yasmin_lowering.h"

namespace koda
{
std::string YasminEmitter::id() const
{
  return "yasmin";
}

VoidResult YasminEmitter::generate(const ir::Program& program, const SymbolRegistry& symbols, const types::TypeRegistry& registry,
                                   const CompilerOptions& options)
{
  mGeneratedFiles.clear();

  std::vector<yasmin::GeneratedFile> files;
  yasmin::Lowering lowering(program, symbols, registry);
  RETURN_ON_FAILURE(lowering.run(files));  // Validate the entire IR before writing anything.

  const auto base = std::filesystem::path(options.outputDir);
  if (options.dryRun)
    return {};

  try
  {
    for (const auto& file : files)
    {
      const auto path = base / file.path;
      std::filesystem::create_directories(path.parent_path());
      std::ofstream out(path, std::ios::binary | std::ios::trunc);
      if (!out)
        return VoidResult::Failed("YASMIN emitter: could not write '{}'", path.string());
      out << file.contents;
      if (!out)
        return VoidResult::Failed("YASMIN emitter: failed writing '{}'", path.string());
      mGeneratedFiles.push_back(path.string());
    }
  } catch (const std::exception& e)
  {
    return VoidResult::Failed("YASMIN emitter: {}", e.what());
  }
  return {};
}

const std::vector<std::string>& YasminEmitter::generatedFiles() const
{
  return mGeneratedFiles;
}
}  // namespace koda
