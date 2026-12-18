#pragma once

#include <QObject>
#include <QStringList>
#include <QVector>
#include <functional>
#include <map>
#include <memory>
#include <string>

#include "plugin/plugin_manifest.h"
#include "plugin_settings_store.h"
#include "plugin_status_store.h"
#include "result.h"

class Pipeline;
class PluginTab;
class PluginActionPalette;

namespace maki
{
class IHostServices;
class IPlugin;
class PluginPipeline;
}  // namespace maki

// All lifecycle operations run on the GUI thread. Plugins never register
// their own settings, views, tools or pipeline actions.
class PluginManager final : public QObject
{
  Q_OBJECT

public:
  enum class State
  {
    Unloaded,
    Installing,
    Loading,
    Loaded,
    Unloading,
    Failed,
    Blocked
  };
  Q_ENUM(State)

  struct PluginInfo
  {
    maki::Manifest manifest;
    State state;
    bool enabled;                // Persisted user preference, not state.
    bool nativeUnloadRequested;  // Explicit plugin.json opt-in.
    QString error;
  };

  struct HostBindings
  {
    // MainWindow supplies its actual host implementation; the manager owns
    // the returned facade. It must not also have a QObject parent.
    std::function<std::unique_ptr<maki::IHostServices>(const maki::Manifest&)> createServices;

    // Block further UI requests/feedback, synchronously destroy dialogs and
    // plugin controls, cancel queued host feedback. Idempotent. Return failure
    // if anything remains unsafe to destroy. Logging stays available.
    // Called while the plugin and its services are still alive.
    std::function<VoidResult(const QString&, maki::IHostServices&)> releaseHostUi;
  };

  PluginManager(maki::PluginPipeline& pipeline, PluginTab& tabs, PluginActionPalette& palette, HostBindings bindings, QObject* parent = nullptr);
  ~PluginManager() override;

  VoidResult discover();
  VoidResult start();
  VoidResult loadPlugin(const QString& pluginId);
  VoidResult unloadPlugin(const QString& pluginId);
  VoidResult reloadPlugin(const QString& pluginId);

  // Persist desired state, then attempt the runtime change.
  VoidResult setEnabled(const QString& pluginId, bool enabled);
  // For the existing settings dialog, which already persisted the status.
  VoidResult applyEnablement(const QString& pluginId);
  VoidResult applyPluginSettings(const QString& pluginId);

  // Must succeed before shared services/UI are destroyed.
  VoidResult shutdown();

  QVector<PluginInfo> plugins() const;
  // Borrowed pointer, valid only during the current activation; don't cache.
  maki::IPlugin* plugin(const QString& pluginId) const;
  PluginSettingsStore& pluginSettings();
  PluginStatusStore& pluginStatus();

signals:
  void pluginDiscovered(const QString& pluginId);
  void stateChanged(const QString& pluginId, PluginManager::State state);
  void pluginLoaded(const QString& pluginId);
  void pluginUnloaded(const QString& pluginId);
  void pluginError(const QString& pluginId, const QString& error);
  void installationRunnerCreated(const QString& pluginId, Pipeline* runner);

private:
  struct Record;

  struct Discovery
  {
    maki::Manifest manifest;
    bool nativeUnload = false;
  };

  std::map<QString, std::unique_ptr<Record>> mRecords;
  QStringList mLoadOrder;
  PluginSettingsStore mPluginSettings;
  PluginStatusStore mPluginStatus;
  maki::PluginPipeline& mPipeline;
  PluginTab& mTabs;
  PluginActionPalette& mPalette;
  HostBindings mBindings;

  // A fresh Pipeline per install; installation is sequential and setup
  // only starts once dependencies have successfully been installed.
  std::unique_ptr<Pipeline> mInstaller;
  QStringList mInstallQueue;
  QString mInstallingId;
  quint64 mInstallEpoch = 0;
  bool mTransition = false;
  bool mStopping = false;

  Record* record(const QString& pluginId) const;
  VoidResult checkIdle() const;
  void setState(Record& record, State state, const QString& error = {});
  VoidResult reportFailure(Record& record, const std::string& error, State state = State::Failed);
  Result<Discovery> readManifest(const QString& directory) const;
  VoidResult refreshManifest(Record& record);

  VoidResult activate(Record& record);
  VoidResult setupAndRegister(Record& record);
  VoidResult retire(Record& record);
  VoidResult prepareLibrarySearch(Record& record);
  void releaseLibrarySearch(Record& record);

  void scheduleInstall();
  void pumpInstallQueue();
  void installationFinished(quint64 epoch, int exitCode, const QString& message);
};
