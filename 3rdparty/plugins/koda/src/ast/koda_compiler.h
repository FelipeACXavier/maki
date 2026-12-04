#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "ast.h"
#include "ast/error_listener.h"
#include "emitters/emitter.h"
#include "koda_ir.h"
#include "koda_plugin.h"
#include "result.h"
#include "semantic_analyzer.h"
#include "symbol_registry.h"
#include "trace/mapping_writer.h"
#include "typing/blackboard_model.h"
#include "typing/type_registry.h"

namespace koda
{
struct CompilerOptions
{
  std::string inputFile;
  std::string outputDir = "./out";

  int verbose = 0;
  bool showHelp = false;
  bool dryRun = false;
  bool showVersion = false;
  bool simulation = false;
  double startWait = 0.0;
  std::shared_ptr<koda::System> ast;
  std::shared_ptr<types::TypeRegistry> typeRegistry;
  std::shared_ptr<maki::trace::MappingWriter> mappingWriter;
  bool checkAll = false;
  std::vector<std::string> emitters = {};

  enum class PluginOption
  {
    NoPlugins = 0,
    PluginsOnly,
    RunAll
  } pluginRule = PluginOption::NoPlugins;
};

class Compiler
{
public:
  Compiler();

  VoidResult parse(const CompilerOptions& options);
  VoidResult generate();

  std::vector<Error> getErrors() const;

  const System& getAST() const;
  const SymbolRegistry& getSymbols() const;
  const SemanticModel& getSemantics() const;
  const ir::Program& getIR() const;

  void printAST() const;

  VoidResult addEmitter(std::shared_ptr<Emitter> emitter);
  VoidResult addPlugin(std::shared_ptr<KodaPlugin> plugin);
  std::vector<std::string> generatedFiles() const;

private:
  CompilerOptions mOptions;
  System mAST;
  SymbolRegistry mSymbols;
  SemanticModel mSemantics;
  ir::Program mIR;

  std::shared_ptr<CollectingErrorListener> mErrorListener;
  std::shared_ptr<types::TypeRegistry> mTypeRegistry;
  std::shared_ptr<types::Blackboard> mBlackboard;
  std::vector<std::shared_ptr<Emitter>> mEmitters;
  std::map<std::string, std::shared_ptr<KodaPlugin>> mPlugins;
  std::vector<std::string> mGeneratedFiles;

  VoidResult runFrontend();
  VoidResult runEmitters();
  VoidResult runPlugins();

  static std::string toFilename(const std::string& name);
  static std::string componentName(const std::string& name);
  static std::string flowName(const std::string& name);
};

}  // namespace koda
