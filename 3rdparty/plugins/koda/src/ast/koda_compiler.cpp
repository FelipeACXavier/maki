#include "koda_compiler.h"

#include <fstream>

#include "cst2ast.h"
#include "declaration_pass.h"
#include "emitters/dezyne/dezyne_emitter.h"
#include "emitters/nuxmv/nuxmv_emitter.h"
#include "emitters/tracer/tracer_emitter.h"
#include "emitters/yasmin/yasmin_emitter.h"
#include "ir_builder.h"
#include "logging.h"
#include "parser/KodaLexer.h"
#include "parser/KodaParser.h"

namespace koda
{
Compiler::Compiler()
{
  mBlackboard = std::make_shared<koda::types::Blackboard>();
  mTypeRegistry = std::make_shared<koda::types::TypeRegistry>();
  mErrorListener = std::make_shared<CollectingErrorListener>();

  mEmitters.push_back(std::make_shared<DezyneEmitter>());
  mEmitters.push_back(std::make_shared<NuXmvEmitter>());
  mEmitters.push_back(std::make_shared<TracerEmitter>());
  mEmitters.push_back(std::make_shared<YasminEmitter>());
}

std::vector<Error> Compiler::getErrors() const
{
  if (!mErrorListener)
    return {};

  return mErrorListener->mErrors;
}

const System& Compiler::getAST() const
{
  return mAST;
}

const SymbolRegistry& Compiler::getSymbols() const
{
  return mSymbols;
}

const SemanticModel& Compiler::getSemantics() const
{
  return mSemantics;
}

const ir::Program& Compiler::getIR() const
{
  return mIR;
}

VoidResult Compiler::parse(const CompilerOptions& options)
{
  mOptions = options;

  if (options.ast)
  {
    // If the AST was provided, just use that one directly
    mAST = *options.ast;
    mTypeRegistry = options.typeRegistry;
    if (mOptions.verbose > 1)
      printAST();

    return VoidResult{};
  }

  LOG_DEBUG("Parsing {}", options.inputFile);
  std::ifstream stream(options.inputFile);
  if (!stream.is_open())
    return VoidResult::Failed("Failed to open: " + options.inputFile);

  antlr4::ANTLRInputStream input(stream);
  KodaLexer lexer(&input);
  antlr4::CommonTokenStream tokens(&lexer);
  KodaParser parser(&tokens);

  parser.removeErrorListeners();
  parser.addErrorListener(mErrorListener.get());

  KodaParser::SystemContext* tree = nullptr;
  try
  {
    tree = parser.system();
  } catch (const std::exception& e)
  {
    return VoidResult::Failed("Failed to parse input file: {}", e.what());
  }

  if (mErrorListener->hasErrors() || tree == nullptr)
  {
    for (const auto& err : mErrorListener->errors)
      LOG_WARNING("{}", err);

    return VoidResult::Failed("Failed to parse input file");
  }

  koda::CST2AST visitor(mTypeRegistry, mErrorListener.get());
  try
  {
    mAST = std::any_cast<System>(visitor.build(tree));
  } catch (const std::bad_any_cast& e)
  {
    return VoidResult::Failed(std::string("Failed to build AST: ") + e.what());
  } catch (const std::invalid_argument& e)
  {
    return VoidResult::Failed(std::string("Failed to build AST: ") + e.what());
  } catch (const std::runtime_error& e)
  {
    return VoidResult::Failed(std::string("Failed to build AST: ") + e.what());
  }

  if (mErrorListener->hasErrors())
  {
    for (const auto& err : mErrorListener->errors)
      LOG_WARNING("{}", err);

    return VoidResult::Failed("Failed to build AST");
  }

  if (mOptions.verbose > 1)
    printAST();

  return VoidResult{};
}

VoidResult Compiler::generate()
{
  mGeneratedFiles.clear();

  auto frontend = runFrontend();
  if (!frontend.IsSuccess())
    return frontend;

  if (mOptions.pluginRule == CompilerOptions::PluginOption::PluginsOnly)
    return runPlugins();

  if (mOptions.emitters.empty())
    LOG_INFO("No emitter selected, running only the frontend");

  auto emitted = runEmitters();
  if (!emitted.IsSuccess())
    return emitted;

  if (mOptions.pluginRule == CompilerOptions::PluginOption::RunAll)
    return runPlugins();

  return VoidResult{};
}

VoidResult Compiler::runFrontend()
{
  // Populate the symbol registry with the necessary information for lookup later, e.g., capabilities, flows,
  // tasks, args... Basically, anything that can be references later
  DeclarationPass declarations(mSymbols, *mTypeRegistry);
  auto declared = declarations.run(mAST);
  if (!declared.IsSuccess())
    return declared;

  // mSymbols.print();

  // With the registry created, we can verify if the semantics of the KODA program make sense
  SemanticAnalyzer semantics(mSymbols, *mTypeRegistry, *mBlackboard);
  auto analyzed = semantics.run(mAST);
  if (!analyzed.IsSuccess())
    return analyzed;

  mSemantics = semantics.model();

  if (mOptions.verbose > 2)
  {
    mSymbols.print();
    mSemantics.print();
    mBlackboard->print();
  }

  // Finally, we build the intermediate representation that emitters can use
  IRBuilder builder(mSymbols, mSemantics, mOptions.mappingWriter);
  auto ir = builder.build(mAST);
  if (!ir.IsSuccess())
    return VoidResult::Failed(ir.ErrorMessage());

  mIR = ir.Value();

  return VoidResult{};
}

VoidResult Compiler::runEmitters()
{
  for (const auto& emitter : mEmitters)
  {
    if (std::count(mOptions.emitters.begin(), mOptions.emitters.end(), emitter->id()) <= 0)
      continue;

    // We create a subfolder per emitter to avoid name clashes
    CompilerOptions emitterOptions = mOptions;
    emitterOptions.outputDir += "/" + emitter->id();

    std::error_code ec;
    std::filesystem::create_directories(emitterOptions.outputDir, ec);
    if (ec)
    {
      LOG_ERROR("Failed to run emitter '{}'. Could not create output directory: {}", emitter->id(), ec.message());
      continue;
    }

    auto result = emitter->generate(mIR, mSymbols, *mTypeRegistry, emitterOptions);
    if (!result.IsSuccess())
      return result;

    const auto& files = emitter->generatedFiles();
    mGeneratedFiles.insert(mGeneratedFiles.end(), files.begin(), files.end());
  }

  return VoidResult();
}

VoidResult Compiler::addEmitter(std::shared_ptr<Emitter> emitter)
{
  if (!emitter)
    return VoidResult::Failed("Invalid, null emitter");

  for (const auto& existing : mEmitters)
    if (existing->id() == emitter->id())
      return VoidResult::Failed("Emitter already exists: " + emitter->id());

  mEmitters.push_back(std::move(emitter));
  return VoidResult{};
}

VoidResult Compiler::addPlugin(std::shared_ptr<KodaPlugin> plugin)
{
  if (!plugin)
    return VoidResult::Failed("Invalid, null plugin");
  if (mPlugins.contains(plugin->id()))
    return VoidResult::Failed("Plugin already exists");

  plugin->toFilename = [](const std::string& name) { return toFilename(name); };
  plugin->componentName = [](const std::string& name) { return componentName(name); };
  plugin->flowName = [](const std::string& name) { return flowName(name); };
  mPlugins[plugin->id()] = std::move(plugin);
  return VoidResult{};
}

VoidResult Compiler::runPlugins()
{
  // Compatibility path: existing plugins still consume the AST. A future plugin-v2
  // interface can consume the semantic model or Koda IR without changing emitters.
  for (const auto& [_, plugin] : mPlugins)
  {
    auto result = plugin->generate(mOptions, mAST);
    if (!result.IsSuccess())
      return result;
  }
  return VoidResult{};
}

std::vector<std::string> Compiler::generatedFiles() const
{
  return mGeneratedFiles;
}

void Compiler::printAST() const
{
  // mTypeRegistry->print();
  mAST.print();
}

std::string Compiler::toFilename(const std::string& name)
{
  if (name.empty())
    return name;
  std::string result = name;
  for (auto& c : result)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return result;
}

std::string Compiler::componentName(const std::string& name)
{
  return "c" + toFilename(name);
}

std::string Compiler::flowName(const std::string& name)
{
  return "f" + toFilename(name);
}

}  // namespace koda
