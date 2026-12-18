#include "plugin_manager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLibrary>
#include <QPluginLoader>
#include <QPointer>
#include <QScopedValueRollback>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <exception>
#include <utility>

#include "app_paths.h"
#include "logging.h"
#include "pipeline/pipeline.h"
#include "pipeline/plugin_action_registry.h"
#include "pipeline/plugin_pipeline.h"
#include "plugin/ihost_services.h"
#include "plugin/iplugin.h"
#include "plugin_action_palette.h"
#include "plugin_tab.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

struct PluginManager::Record
{
  maki::Manifest manifest;
  State state = State::Unloaded;
  QString error;
  bool nativeUnload = false;

  // Destruction order is intentional: loader before services.
  std::unique_ptr<maki::IHostServices> services;
  std::unique_ptr<QPluginLoader> loader;
  QPointer<QObject> object;
  maki::IPlugin* plugin = nullptr;
  bool setupEntered = false;
  bool uiReleased = false;
  bool teardownDone = false;

#ifdef Q_OS_WIN
  DLL_DIRECTORY_COOKIE dllCookie = nullptr;
#endif
};

PluginManager::PluginManager(maki::PluginPipeline& pipeline, PluginTab& tabs, PluginActionPalette& palette, HostBindings bindings, QObject* parent)
    : QObject(parent)
    , mPluginSettings(QDir(AppPaths::userConfigDir()))
    , mPluginStatus(QDir(AppPaths::userConfigDir()))
    , mPipeline(pipeline)
    , mTabs(tabs)
    , mPalette(palette)
    , mBindings(std::move(bindings))
{
  connect(&mPipeline, &maki::PluginPipeline::pipelineFinished, this, [this] { scheduleInstall(); }, Qt::QueuedConnection);
}

PluginManager::~PluginManager()
{
  // Fail closed rather than silently destroying a facade that a live plugin
  // still references. MainWindow should call shutdown before destroying UI
  // and handle a failure (e.g. reject closing until workers have stopped).
  const auto result = shutdown();
  if (!result)
    qFatal("PluginManager destroyed without safe shutdown: %s", result.ErrorMessage().c_str());
}

PluginSettingsStore& PluginManager::pluginSettings()
{
  return mPluginSettings;
}

PluginStatusStore& PluginManager::pluginStatus()
{
  return mPluginStatus;
}

PluginManager::Record* PluginManager::record(const QString& id) const
{
  const auto it = mRecords.find(id);
  return it == mRecords.end() ? nullptr : it->second.get();
}

maki::IPlugin* PluginManager::plugin(const QString& id) const
{
  const auto* entry = record(id);
  return entry && entry->state == State::Loaded ? entry->plugin : nullptr;
}

QVector<PluginManager::PluginInfo> PluginManager::plugins() const
{
  QVector<PluginInfo> result;
  result.reserve(mRecords.size());
  for (const auto& [id, entry] : mRecords)
    result.append(PluginInfo{entry->manifest, entry->state, mPluginStatus.isEnabled(id), entry->nativeUnload, entry->error});
  return result;
}

VoidResult PluginManager::checkIdle() const
{
  if (QThread::currentThread() != thread())
    return VoidResult::Failed("Plugin lifecycle operations require the GUI thread");
  if (mTransition || mStopping || mTabs.isDispatching())
    return VoidResult::Failed("Plugin lifecycle is busy");
  if (mPipeline.isRunning())
    return VoidResult::Failed("Finish the generation pipeline before changing plugins");
  return VoidResult();
}

void PluginManager::setState(Record& entry, State state, const QString& error)
{
  entry.state = state;
  entry.error = QString(error.constData(), error.size());
  emit stateChanged(entry.manifest.id, state);
}

VoidResult PluginManager::reportFailure(Record& entry, const std::string& error, State state)
{
  const auto message = QString::fromStdString(error);
  setState(entry, state, message);
  emit pluginError(entry.manifest.id, message);
  return VoidResult::Failed(error);
}

Result<PluginManager::Discovery> PluginManager::readManifest(const QString& directory) const
{
  QFile file(QDir(directory).filePath("plugin.json"));
  if (!file.open(QIODevice::ReadOnly))
    return Result<Discovery>::Failed("No readable plugin.json in {}", directory);

  QJsonParseError error;
  const auto doc = QJsonDocument::fromJson(file.readAll(), &error);
  if (error.error != QJsonParseError::NoError || !doc.isObject())
    return Result<Discovery>::Failed("Invalid plugin manifest in {}", directory);

  const auto object = doc.object();
  auto manifest = maki::Manifest::fromJson(QDir(directory).absolutePath(), object);
  if (!AppPaths::validStorageKey(manifest.id) || manifest.name.trimmed().isEmpty() || manifest.version.trimmed().isEmpty() ||
      manifest.entryPoint.trimmed().isEmpty())
    return Result<Discovery>::Failed("Incomplete or invalid plugin manifest in {}", directory);

  // Default: safely reset the Qt plugin instance, keeping its binary mapped.
  // Opt in only after auditing all Qt metatypes, callbacks and library objects.
  return Discovery{std::move(manifest), object.value("hotUnload").toBool(false)};
}

VoidResult PluginManager::discover()
{
  RETURN_ON_FAILURE(checkIdle());
  QScopedValueRollback<bool> transition(mTransition, true);

  for (const auto& path : AppPaths::pluginSearchPaths())
  {
    QDir search(path);
    for (const auto& directory : search.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
      const QString root = search.absoluteFilePath(directory);
      if (!QFileInfo::exists(QDir(root).filePath("plugin.json")))
        continue;

      auto discovered = readManifest(root);
      if (!discovered)
      {
        LOG_WARNING("{}", discovered.ErrorMessage());
        continue;
      }

      auto info = discovered.Value();
      const auto duplicate = std::find_if(mRecords.cbegin(), mRecords.cend(),
                                          [&](const auto& pair) { return pair.first.compare(info.manifest.id, Qt::CaseInsensitive) == 0; });
      if (duplicate != mRecords.cend())
      {
        if (duplicate->second->manifest.pluginRoot != info.manifest.pluginRoot)
          LOG_WARNING("Ignoring duplicate plugin '{}' from {}", info.manifest.id, root);
        continue;
      }

      auto schema = mPluginSettings.discover(info.manifest);
      if (!schema)
      {
        LOG_WARNING("{}", schema.ErrorMessage());
        continue;
      }
      auto status = mPluginStatus.importLegacy(info.manifest.id, info.manifest.name);
      if (!status)
        LOG_WARNING("{}", status.ErrorMessage());

      auto entry = std::make_unique<Record>();
      entry->manifest = std::move(info.manifest);
      entry->nativeUnload = info.nativeUnload;
      const auto id = entry->manifest.id;
      mRecords.emplace(id, std::move(entry));
      emit pluginDiscovered(id);
    }
  }

  return VoidResult();
}

VoidResult PluginManager::start()
{
  RETURN_ON_FAILURE(discover());
  QStringList failures;
  for (const auto& info : plugins())
  {
    if (!info.enabled)
      continue;
    const auto result = loadPlugin(info.manifest.id);
    if (!result)
      failures.append(QString::fromStdString(result.ErrorMessage()));
  }
  if (!failures.isEmpty())
    return VoidResult::Failed("Some plugins failed to load: {}", failures.join("; "));
  return VoidResult();
}

VoidResult PluginManager::refreshManifest(Record& entry)
{
  auto discovered = readManifest(entry.manifest.pluginRoot);
  if (!discovered)
    return VoidResult::Failed(discovered.ErrorMessage());
  auto info = discovered.Value();
  if (info.manifest.id != entry.manifest.id || info.manifest.name != entry.manifest.name)
    return VoidResult::Failed("Plugin ID or legacy pipeline namespace changed; restart/migrate project IDs");

  RETURN_ON_FAILURE(mPluginSettings.updateManifest(info.manifest));
  entry.manifest = std::move(info.manifest);
  entry.nativeUnload = info.nativeUnload;
  return VoidResult();
}

VoidResult PluginManager::loadPlugin(const QString& id)
{
  RETURN_ON_FAILURE(checkIdle());
  auto* entry = record(id);
  if (!entry)
    return VoidResult::Failed("Unknown plugin '{}'", id);
  if (!mPluginStatus.isEnabled(id))
    return VoidResult::Failed("Plugin '{}' is disabled", id);
  if (entry->state == State::Loaded || entry->state == State::Installing)
    return VoidResult();
  if (entry->loader || entry->services || entry->state == State::Blocked)
    return VoidResult::Failed("Plugin '{}' requires successful teardown before loading again", id);
  if (!mBindings.createServices || !mBindings.releaseHostUi)
    return VoidResult::Failed("Plugin host bindings are incomplete");

  QScopedValueRollback<bool> transition(mTransition, true);
  auto refreshed = refreshManifest(*entry);
  if (!refreshed)
    return reportFailure(*entry, refreshed.ErrorMessage());

  if (!entry->manifest.installationSteps.isEmpty() && mPluginStatus.installedVersion(id) != entry->manifest.version)
  {
    setState(*entry, State::Installing);
    mInstallQueue.append(id);
    scheduleInstall();
    return VoidResult();  // Accepted; final outcome is published through stateChanged.
  }

  return activate(*entry);
}

VoidResult PluginManager::prepareLibrarySearch(Record& entry)
{
#ifdef Q_OS_WIN
  if (!entry.manifest.libs.isEmpty())
  {
    const auto folder = QFileInfo(entry.manifest.pluginPath()).absolutePath();
    entry.dllCookie = AddDllDirectory(reinterpret_cast<LPCWSTR>(folder.utf16()));
    if (!entry.dllCookie)
      return VoidResult::Failed("Failed to add DLL directory '{}'", folder);
  }
#else
  Q_UNUSED(entry);
#endif
  return VoidResult();
}

void PluginManager::releaseLibrarySearch(Record& entry)
{
#ifdef Q_OS_WIN
  if (entry.dllCookie)
  {
    RemoveDllDirectory(entry.dllCookie);
    entry.dllCookie = nullptr;
  }
#else
  Q_UNUSED(entry);
#endif
}

VoidResult PluginManager::activate(Record& entry)
{
  setState(entry, State::Loading);
  auto result = [&]() -> VoidResult {
    try
    {
      RETURN_ON_FAILURE(prepareLibrarySearch(entry));

      entry.loader = std::make_unique<QPluginLoader>(entry.manifest.pluginPath());
      // Check the IID before calling instance() or loading old plugin code.
      if (entry.loader->metaData().value("IID").toString() != MAKI_GENERATORPLUGIN_IID)
        return VoidResult::Failed("Plugin '{}' uses an incompatible SDK IID", entry.manifest.id);

      auto hints = entry.loader->loadHints();
      hints.setFlag(QLibrary::PreventUnloadHint, !entry.nativeUnload);
      entry.loader->setLoadHints(hints);

      if (!entry.loader->load())
        return VoidResult::Failed("Could not load {}: {}", entry.manifest.id, entry.loader->errorString());

      entry.object = entry.loader->instance();
      if (!entry.object)
        return VoidResult::Failed("Could not construct {}: {}", entry.manifest.id, entry.loader->errorString());

      entry.plugin = qobject_cast<maki::IPlugin*>(entry.object.data());
      if (!entry.plugin)
        return VoidResult::Failed("Plugin '{}' does not implement IPlugin", entry.manifest.id);

      return setupAndRegister(entry);
    } catch (const std::exception& e)
    {
      return VoidResult::Failed("Plugin '{}' setup threw: {}", entry.manifest.id, e.what());
    } catch (...)
    {
      return VoidResult::Failed("Plugin '{}' setup threw", entry.manifest.id);
    }
  }();

  if (!result)
  {
    // Contribution locals have been destroyed before rollback. No plugin
    // pointer escapes if activation fails partway through.
    const std::string error = result.ErrorMessage();
    const auto cleaned = retire(entry);
    if (!cleaned)
      return reportFailure(entry, error + "; rollback blocked: " + cleaned.ErrorMessage(), State::Blocked);
    return reportFailure(entry, error);
  }

  if (entry.manifest.installationSteps.isEmpty())
  {
    const auto status = mPluginStatus.setInstalledVersion(entry.manifest.id, entry.manifest.version);
    if (!status)
      LOG_WARNING("{}", status.ErrorMessage());
  }

  mLoadOrder.removeAll(entry.manifest.id);
  mLoadOrder.append(entry.manifest.id);
  setState(entry, State::Loaded);
  emit pluginLoaded(entry.manifest.id);
  return VoidResult();
}

VoidResult PluginManager::setupAndRegister(Record& entry)
{
  // Pure schema query: no host callbacks, no worker creation.
  auto effective = mPluginSettings.registerDefinitions(entry.manifest.id, entry.plugin->settings());
  if (!effective)
    return VoidResult::Failed(effective.ErrorMessage());

  entry.services = mBindings.createServices(entry.manifest);
  if (!entry.services)
    return VoidResult::Failed("Host service factory returned null");

  const maki::PluginContext context{.manifest = entry.manifest,
                                    .assetDir = QDir(QDir(entry.manifest.pluginRoot).filePath("assets")),
                                    .settings = effective.Value(),
                                    .services = entry.services.get()};

  entry.setupEntered = true;
  if (!entry.plugin->setup(context))
    return VoidResult::Failed("Plugin '{}' rejected setup", entry.manifest.id);

  // Pull the contributions ONCE, after successful initialization.
  const auto actions = entry.plugin->pipelineActions();
  const auto views = entry.plugin->views();
  const auto tools = entry.plugin->tools();

  auto& registry = maki::PipelineActionRegistry::instance();
  RETURN_ON_FAILURE(registry.registerActions(entry.manifest.id, actions));
  RETURN_ON_FAILURE(mPalette.registerActions(entry.manifest, actions));
  RETURN_ON_FAILURE(mTabs.registerContributions(entry.manifest.id, entry.manifest.name, views, tools));
  return VoidResult();
}

VoidResult PluginManager::retire(Record& entry)
{
  const auto id = entry.manifest.id;
  auto& registry = maki::PipelineActionRegistry::instance();

  // On normal unloading this is also checked before entering Unloading.
  RETURN_ON_FAILURE(registry.canUnregisterPlugin(id));

  // Remove executable contributions and all widgets/factories before
  // destroying plugin-owned state. These operations are idempotent.
  RETURN_ON_FAILURE(registry.unregisterPlugin(id));
  mPalette.removePlugin(id);
  RETURN_ON_FAILURE(mTabs.deregisterPlugin(id));

  try
  {
    if (entry.services && !entry.uiReleased)
    {
      RETURN_ON_FAILURE(mBindings.releaseHostUi(id, *entry.services));
      entry.uiReleased = true;
    }

    // tearDown is mandatory after any attempted setup, including failures.
    // Logging and the shared document/traceability services still exist.
    if (entry.setupEntered && !entry.teardownDone)
    {
      if (!entry.object || !entry.plugin || !entry.plugin->tearDown())
        return VoidResult::Failed("Plugin '{}' did not finish tearDown", id);
      entry.teardownDone = true;
    }
  } catch (const std::exception& e)
  {
    return VoidResult::Failed("Plugin '{}' teardown threw: {}", id, e.what());
  } catch (...)
  {
    return VoidResult::Failed("Plugin '{}' teardown threw", id);
  }

  // Root QObject ownership belongs to QPluginLoader, never delete it yourself.
  if (entry.loader && entry.loader->isLoaded() && !entry.loader->unload())
    return VoidResult::Failed("Could not unload '{}': {}", id, entry.loader->errorString());

  // A different loader may still reference the instance. Do not destroy
  // its facade in that case, even if this loader is no longer active.
  if (entry.object)
    return VoidResult::Failed("Plugin '{}' instance is still alive", id);

  entry.plugin = nullptr;
  entry.loader.reset();
  releaseLibrarySearch(entry);
  entry.services.reset();  // Last: plugin destructor may have logged through it.
  entry.setupEntered = false;
  entry.uiReleased = false;
  entry.teardownDone = false;
  mLoadOrder.removeAll(id);

  return VoidResult();
}

VoidResult PluginManager::unloadPlugin(const QString& id)
{
  RETURN_ON_FAILURE(checkIdle());
  auto* entry = record(id);
  if (!entry)
    return VoidResult::Failed("Unknown plugin '{}'", id);
  QScopedValueRollback<bool> transition(mTransition, true);
  if (entry->state == State::Installing)
  {
    if (mInstallingId == id)
      return VoidResult::Failed("Installation is still running for '{}'", id);
    mInstallQueue.removeAll(id);
    setState(*entry, State::Unloaded);
    return VoidResult();
  }
  if (!entry->loader && !entry->services)
  {
    setState(*entry, State::Unloaded);
    return VoidResult();
  }

  RETURN_ON_FAILURE(mPipeline.releaseIdleResources());
  RETURN_ON_FAILURE(maki::PipelineActionRegistry::instance().canUnregisterPlugin(id));

  setState(*entry, State::Unloading);
  auto result = retire(*entry);
  if (!result)
    return reportFailure(*entry, result.ErrorMessage(), State::Blocked);

  setState(*entry, State::Unloaded);
  emit pluginUnloaded(id);
  return VoidResult();
}

VoidResult PluginManager::reloadPlugin(const QString& id)
{
  RETURN_ON_FAILURE(unloadPlugin(id));
  return loadPlugin(id);
}

VoidResult PluginManager::setEnabled(const QString& id, bool enabled)
{
  if (QThread::currentThread() != thread() || mTransition || mStopping)
    return VoidResult::Failed("Plugin lifecycle is busy");
  if (!record(id))
    return VoidResult::Failed("Unknown plugin '{}'", id);

  // This is the desired status and remains saved even if the runtime action
  // fails. The UI can show both values (e.g. disabled, but teardown blocked).
  RETURN_ON_FAILURE(mPluginStatus.setEnabled(id, enabled));
  return applyEnablement(id);
}

VoidResult PluginManager::applyEnablement(const QString& id)
{
  if (!record(id))
    return VoidResult::Failed("Unknown plugin '{}'", id);

  return mPluginStatus.isEnabled(id) ? loadPlugin(id) : unloadPlugin(id);
}

VoidResult PluginManager::applyPluginSettings(const QString& id)
{
  RETURN_ON_FAILURE(checkIdle());
  auto* active = plugin(id);
  if (!active)
    return VoidResult();  // Saved values will be applied at next setup.

  QScopedValueRollback<bool> transition(mTransition, true);
  try
  {
    active->settingsChanged(mPluginSettings.getPluginSettings(id));
    return VoidResult();
  } catch (const std::exception& e)
  {
    return VoidResult::Failed("Settings saved, but '{}' could not apply them: {}", id, e.what());
  } catch (...)
  {
    return VoidResult::Failed("Settings saved, but '{}' could not apply them", id);
  }
}

void PluginManager::scheduleInstall()
{
  QTimer::singleShot(0, this, [this] { pumpInstallQueue(); });
}

void PluginManager::pumpInstallQueue()
{
  if (mStopping || mPipeline.isRunning() || mInstaller || mInstallQueue.isEmpty())
    return;
  if (mTransition || mTabs.isDispatching())
  {
    QTimer::singleShot(50, this, [this] { pumpInstallQueue(); });
    return;
  }

  QScopedValueRollback<bool> transition(mTransition, true);
  const auto id = mInstallQueue.takeFirst();
  auto* entry = record(id);
  if (!entry || entry->state != State::Installing)
  {
    scheduleInstall();
    return;
  }
  if (!mPluginStatus.isEnabled(id))
  {
    setState(*entry, State::Unloaded);
    scheduleInstall();
    return;
  }

  // The actual version may have been installed while this request was queued.
  if (mPluginStatus.installedVersion(id) == entry->manifest.version)
  {
    activate(*entry);
    scheduleInstall();
    return;
  }

  mInstaller = std::make_unique<Pipeline>();
  mInstallingId = id;
  const auto epoch = ++mInstallEpoch;
  connect(mInstaller.get(), &Pipeline::finishedLast, this, [this, epoch](const Pipeline::Info&, int exitCode, const QString& message) {
    // Never delete a running Pipeline on its own finishedLast stack.
    QTimer::singleShot(0, this, [this, epoch, exitCode, message] { installationFinished(epoch, exitCode, message); });
  });
  emit installationRunnerCreated(id, mInstaller.get());

  mInstaller->startGroup(id);
  for (const auto& step : entry->manifest.installationSteps)
  {
    auto* process = new QProcess(mInstaller.get());
    process->setWorkingDirectory(entry->manifest.pluginRoot);
    process->setProgram(step.command);
    process->setArguments(step.args);
    const auto added = mInstaller->add(process, maki::OnFail::STOP);
    if (!added)
    {
      delete process;
      mInstaller.reset();
      mInstallingId.clear();
      reportFailure(*entry, added.ErrorMessage());
      scheduleInstall();
      return;
    }
  }
  mInstaller->endGroup();

  auto result = mInstaller->start();
  if (!result)
  {
    mInstaller.reset();
    mInstallingId.clear();
    reportFailure(*entry, result.ErrorMessage());
    scheduleInstall();
  }
}

void PluginManager::installationFinished(quint64 epoch, int exitCode, const QString& message)
{
  if (epoch != mInstallEpoch || !mInstaller || mStopping)
    return;
  if (mTransition || mTabs.isDispatching())
  {
    QTimer::singleShot(50, this, [this, epoch, exitCode, message] { installationFinished(epoch, exitCode, message); });
    return;
  }

  QScopedValueRollback<bool> transition(mTransition, true);
  auto* entry = record(mInstallingId);
  mInstaller.reset();
  mInstallingId.clear();

  if (entry)
  {
    if (exitCode != 0)
      reportFailure(*entry, QString("Installation failed (%1): %2").arg(exitCode).arg(message).toStdString());
    else
    {
      auto recorded = mPluginStatus.setInstalledVersion(entry->manifest.id, entry->manifest.version);
      if (!recorded)
        reportFailure(*entry, recorded.ErrorMessage());
      else if (!mPluginStatus.isEnabled(entry->manifest.id))
        setState(*entry, State::Unloaded);
      else
        // pumpInstallQueue sees the installed version and activates when idle.
        mInstallQueue.prepend(entry->manifest.id);
    }
  }
  scheduleInstall();
}

VoidResult PluginManager::shutdown()
{
  // Idempotent even when called again in the destructor after UI has been
  // torn down. Once stopped, no plugin records hold executable objects.
  if (mStopping)
    return VoidResult();

  RETURN_ON_FAILURE(checkIdle());
  QScopedValueRollback<bool> transition(mTransition, true);
  mStopping = true;

  // Cancel installation (owned by MAKI, not by a plugin).
  if (mInstaller)
  {
    auto aborted = mInstaller->abort(true);
    if (mInstaller->isRunning())
    {
      mStopping = false;
      return VoidResult::Failed("Installation is still running; retry shutdown");
    }
    if (!aborted)
      LOG_WARNING("{}", aborted.ErrorMessage());
    mInstaller->disconnect(this);
    mInstaller.reset();
  }
  mInstallQueue.clear();
  ++mInstallEpoch;
  mInstallingId.clear();

  auto released = mPipeline.releaseIdleResources();
  if (!released)
  {
    mStopping = false;
    return released;
  }

  // Reverse activation order. Include partially loaded/blocked records too.
  QStringList order = mLoadOrder;
  for (const auto& [id, entry] : mRecords)
    if (!order.contains(id))
      order.append(id);

  for (auto it = order.crbegin(); it != order.crend(); ++it)
  {
    auto* entry = record(*it);
    if (!entry)
      continue;
    if (entry->loader || entry->services)
    {
      setState(*entry, State::Unloading);
      auto result = retire(*entry);
      if (!result)
      {
        mStopping = false;
        return reportFailure(*entry, result.ErrorMessage(), State::Blocked);
      }
      emit pluginUnloaded(*it);
    }
    setState(*entry, State::Unloaded);
  }
  return VoidResult();
}
