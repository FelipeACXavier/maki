#include "settings_manager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include "common/app_configs.h"
#include "logging.h"
#include "macros.h"
#include "oclero/qlementine/style/Theme.hpp"
#include "plugin/isettings.h"
#include "result.h"
#include "type_helpers.h"
#include "widgets/dialogs/prompt.h"

#define LOAD_SETTING(MEMBER, FIELD, TYPE)                            \
  do                                                                 \
  {                                                                  \
    auto tmp##FIELD = mSettings.value("" #FIELD, MEMBER.FIELD);      \
    if (!tmp##FIELD.isValid())                                       \
    {                                                                \
      LOG_ERROR("Settings are corrupted field is invalid: " #FIELD); \
      return;                                                        \
    }                                                                \
    MEMBER.FIELD = tmp##FIELD.to##TYPE();                            \
  } while (false);

#define SAVE_SETTING(MEMBER, FIELD)              \
  do                                             \
  {                                              \
    mSettings.setValue("" #FIELD, MEMBER.FIELD); \
  } while (false);

SettingsManager::SettingsManager(oclero::qlementine::ThemeManager* themeManager, QObject* parent)
    : QObject(parent)
    , mSettings(Config::ORGANIZATION_NAME, Config::APPLICATION_NAME)
    , mThemeManager(themeManager)
{
  // mAvailableThemes = Config::discoverThemes();
  load();
}

GeneralSettings SettingsManager::general() const
{
  return mGeneral;
}

AppearanceSettings SettingsManager::appearance() const
{
  return mAppearance;
}

GenerationSettings SettingsManager::generation() const
{
  return mGeneration;
}

PluginSettings SettingsManager::plugins() const
{
  return mPluginSettings;
}

std::vector<oclero::qlementine::Theme> SettingsManager::availableThemes() const
{
  return mThemeManager->themes();
}

Result<oclero::qlementine::Theme> SettingsManager::themeByName(const QString& themeName) const
{
  auto theme = maki::findIf(availableThemes(), [&themeName](const auto& opt) { return opt.meta.name == themeName; });
  if (theme)
    return *theme;

  return Result<oclero::qlementine::Theme>::Failed("No theme named: {}", themeName);
}

void SettingsManager::themeCreated(const QString& themePath)
{
  // Refresh the user themes
  mThemeManager->loadDirectory(themePath);
}

void SettingsManager::load()
{
  if (!QFile(mSettings.fileName()).exists())
    return;

  LOG_DEBUG("Loading from: {}", mSettings.fileName());
  mSettings.beginGroup("General");
  LOAD_SETTING(mGeneral, restoreLastSession, Bool);
  LOAD_SETTING(mGeneral, restoreLastSession, Bool);
  LOAD_SETTING(mGeneral, autosaveEnabled, Bool);
  LOAD_SETTING(mGeneral, autosaveIntervalMinutes, Int);
  LOAD_SETTING(mGeneral, confirmOnCloseWithExecution, Bool);
  LOAD_SETTING(mGeneral, enableDebugLogs, Bool);
  LOAD_SETTING(mGeneral, showLogFile, Bool);
  LOAD_SETTING(mGeneral, showLogLine, Bool);
  LOAD_SETTING(mGeneral, persistentNotifications, Bool);
  LOAD_SETTING(mGeneral, notificationFadeTime, Int);
  LOAD_SETTING(mGeneral, recentHistorySize, Int);
  LOAD_SETTING(mGeneral, maximumLogHistory, Int);
  LOAD_SETTING(mGeneral, showWelcomeMessage, Bool);
  LOAD_SETTING(mGeneral, showTourOnStart, Bool);
  LOAD_SETTING(mGeneral, language, String);
  LOAD_SETTING(mGeneral, lastOpenFileDir, String);

  mSettings.beginGroup("RecentFiles");
  const QStringList recentFiles = mSettings.childKeys();
  mGeneral.recentFiles.resize(recentFiles.size());
  for (const auto& key : recentFiles)
  {
    bool ok = false;
    auto index = key.toInt(&ok);
    auto file = mSettings.value(key, "").toString();
    if (!ok || file.isEmpty())
    {
      LOG_ERROR("Corrupted save");
      mGeneral.recentFiles.clear();
      break;
    }

    mGeneral.recentFiles[index] = file;
  }
  mSettings.endGroup();
  mSettings.endGroup();

  mSettings.beginGroup("Appearance");
  LOAD_SETTING(mAppearance, theme, String);
  LOAD_SETTING(mAppearance, uiScalePercent, Int);
  LOAD_SETTING(mAppearance, showCanvasGrid, Bool);
  LOAD_SETTING(mAppearance, nativeMenuBar, Bool);
  LOAD_SETTING(mAppearance, nodeCornerRadius, Int);
  LOAD_SETTING(mAppearance, numberOfColumns, Int);
  LOAD_SETTING(mAppearance, numberOfColumnsTask, Int);
  LOAD_SETTING(mAppearance, edgeShape, Int);
  LOAD_SETTING(mAppearance, startLogFilterExpanded, Bool);
  mSettings.endGroup();

  mSettings.beginGroup("Generation");
  LOAD_SETTING(mGeneration, generationDir, String);
  LOAD_SETTING(mGeneration, pluginSearchPaths, StringList);
  LOAD_SETTING(mGeneration, focusOnVerification, Bool);
  LOAD_SETTING(mGeneration, focusOnSimulation, Bool);
  LOAD_SETTING(mGeneration, focusOnError, Bool);
  LOAD_SETTING(mGeneration, focusOnMonitoring, Bool);
  mSettings.endGroup();

  mSettings.beginGroup("Plugins");
  LOAD_SETTING(mPluginSettings, defaultPlugin, String);
  LOAD_SETTING(mPluginSettings, showCombinedLogs, Bool);
  const QStringList pluginGroups = mSettings.childGroups();
  for (const QString& pg : pluginGroups)
  {
    mSettings.beginGroup(pg);

    PluginInfo info;
    info.name = mSettings.value("name", info.name).toString();
    info.enabled = mSettings.value("enabled", info.enabled).toBool();
    info.version = maki::PluginVersion::fromString(mSettings.value("version", "").toString());
    info.icon = mSettings.value("icon", "").toString();
    info.registered = false;

    const QStringList settingGroups = mSettings.childGroups();
    info.settings.resize(settingGroups.size());
    for (const QString& sg : settingGroups)
    {
      mSettings.beginGroup(sg);
      int index = mSettings.value("index", 0).toInt();

      maki::SettingField setting;
      setting.setKey(mSettings.value("key", setting.getKey()).toString());
      setting.setLabel(mSettings.value("label", setting.getLabel()).toString());
      setting.setDescription(mSettings.value("description", setting.getDescription()).toString());
      const auto currentValue = mSettings.value("value");
      if (currentValue.typeId() == QMetaType::QJsonObject)
        setting.setValue(maki::Value::fromJson(currentValue.toJsonObject()));
      else
        LOG_DEBUG("Not enabling value for {} ({}), type: {}", setting.getKey(), info.name, currentValue.typeId());

      const auto defaultValue = mSettings.value("defaultValue");
      if (defaultValue.typeId() == QMetaType::QJsonObject)
        setting.setDefaultValue(maki::Value::fromJson(defaultValue.toJsonObject()));
      else
        LOG_DEBUG("Not enabling defaultValue for {} ({}), type: {}", setting.getKey(), info.name, defaultValue.typeId());

      const auto type = mSettings.value("type");
      if (type.typeId() == QMetaType::QJsonObject)
      {
        const auto typeRef = maki::typeReferenceFromJson(type.toJsonObject());
        if (typeRef.IsSuccess())
          setting.setType(typeRef.Value());
      }
      else
        LOG_DEBUG("Not enabling type for {} ({}), type: {}", setting.getKey(), info.name, type.typeId());

      const auto metadata = mSettings.value("metadata");
      if (metadata.typeId() == QMetaType::QJsonObject)
      {
        const auto value = maki::Value::fromJson(metadata.toJsonObject());
        if (value.isRecord())
          setting.setMetadata(value.toRecord());
      }

      LOG_DEBUG("Adding setting {} ({}) to index {} of {}", setting.getKey(), setting.getValue().toReadable(), index, info.settings.size());
      info.settings[index] = setting;
      mSettings.endGroup();  // setting.name
    }
    mPluginSettings.plugins[info.name] = info;
    mSettings.endGroup();  // plugin.name
  }
  mSettings.endGroup();

  // Make sure the tmps are up to date
  mTmpGeneral = mGeneral;
  mTmpAppearance = mAppearance;
  mTmpGeneration = mGeneration;
  mTmpPluginSettings = mPluginSettings;
}

void SettingsManager::save()
{
  mSettings.beginGroup("General");
  SAVE_SETTING(mGeneral, restoreLastSession);
  SAVE_SETTING(mGeneral, autosaveEnabled);
  SAVE_SETTING(mGeneral, autosaveIntervalMinutes);
  SAVE_SETTING(mGeneral, confirmOnCloseWithExecution);
  SAVE_SETTING(mGeneral, enableDebugLogs);
  SAVE_SETTING(mGeneral, showLogFile);
  SAVE_SETTING(mGeneral, showLogLine);
  SAVE_SETTING(mGeneral, persistentNotifications);
  SAVE_SETTING(mGeneral, notificationFadeTime);
  SAVE_SETTING(mGeneral, recentHistorySize);
  SAVE_SETTING(mGeneral, maximumLogHistory);
  SAVE_SETTING(mGeneral, showWelcomeMessage);
  SAVE_SETTING(mGeneral, showTourOnStart);
  SAVE_SETTING(mGeneral, language);
  SAVE_SETTING(mGeneral, lastOpenFileDir);
  mSettings.beginGroup("RecentFiles");
  for (int i = 0; i < mGeneral.recentFiles.size(); ++i)
    mSettings.setValue(QString("%1").arg(i), mGeneral.recentFiles.at(i));
  mSettings.endGroup();  // RecentFiles
  mSettings.endGroup();  // General

  mSettings.beginGroup("Appearance");
  SAVE_SETTING(mAppearance, theme);
  SAVE_SETTING(mAppearance, uiScalePercent);
  SAVE_SETTING(mAppearance, showCanvasGrid);
  SAVE_SETTING(mAppearance, startLogFilterExpanded);
  SAVE_SETTING(mAppearance, nativeMenuBar);
  SAVE_SETTING(mAppearance, nodeCornerRadius);
  SAVE_SETTING(mAppearance, numberOfColumns);
  SAVE_SETTING(mAppearance, numberOfColumnsTask);
  SAVE_SETTING(mAppearance, edgeShape);
  mSettings.endGroup();  // Appearance

  mSettings.beginGroup("Generation");
  SAVE_SETTING(mGeneration, generationDir);
  SAVE_SETTING(mGeneration, pluginSearchPaths);
  SAVE_SETTING(mGeneration, focusOnVerification);
  SAVE_SETTING(mGeneration, focusOnSimulation);
  SAVE_SETTING(mGeneration, focusOnError);
  SAVE_SETTING(mGeneration, focusOnMonitoring);
  mSettings.endGroup();

  mSettings.beginGroup("Plugins");
  SAVE_SETTING(mPluginSettings, defaultPlugin);
  SAVE_SETTING(mPluginSettings, showCombinedLogs);
  for (const auto& plugin : plugins().plugins)
  {
    if (!plugin.registered || plugin.name.isEmpty())
      continue;

    mSettings.beginGroup(plugin.name);
    mSettings.setValue("name", plugin.name);
    mSettings.setValue("version", plugin.version.toString());
    mSettings.setValue("enabled", plugin.enabled);
    mSettings.setValue("icon", plugin.icon);
    for (int i = 0; i < plugin.settings.size(); ++i)
    {
      const auto setting = plugin.settings.at(i);
      mSettings.beginGroup(setting.getKey());
      mSettings.setValue("key", setting.getKey());
      mSettings.setValue("index", i);
      mSettings.setValue("label", setting.getLabel());
      mSettings.setValue("description", setting.getDescription());
      mSettings.setValue("value", setting.getValue().toJson());
      mSettings.setValue("defaultValue", setting.getDefaultValue().toJson());
      mSettings.setValue("metadata", maki::Value::createRecord(setting.getMetadata()).toJson());
      mSettings.setValue("type", maki::typeReferenceToJson(setting.getType()));
      mSettings.endGroup();  // setting.key
    }
    mSettings.endGroup();  // plugin.name
  }
  mSettings.endGroup();  // Plugins

  mSettings.sync();
}

void SettingsManager::applySettings()
{
  bool changed = false;
  if (mGeneral != mTmpGeneral)
  {
    mGeneral = mTmpGeneral;
    changed = true;
  }

  if (mGeneration != mTmpGeneration)
  {
    mGeneration = mTmpGeneration;
    changed = true;
  }

  if (mAppearance != mTmpAppearance)
  {
    mAppearance = mTmpAppearance;
    changed = true;
  }

  if (mPluginSettings != mTmpPluginSettings)
  {
    mPluginSettings = mTmpPluginSettings;
    changed = true;
  }

  if (changed)
  {
    save();
    emit settingsChanged();
  }
}

void SettingsManager::setGeneral(const GeneralSettings& s)
{
  mTmpGeneral = s;
}

void SettingsManager::setAppearance(const AppearanceSettings& s)
{
  mTmpAppearance = s;
}

void SettingsManager::setGeneration(const GenerationSettings& s)
{
  mTmpGeneration = s;
}

void SettingsManager::setPlugins(const PluginSettings& settings)
{
  mTmpPluginSettings = settings;
}

void SettingsManager::addRecentFile(const QString& s)
{
  // Check if the file was already added so we fix the order
  if (mTmpGeneral.recentFiles.contains(s))
    mTmpGeneral.recentFiles.removeIf([s](const QString& file) { return file == s; });

  mTmpGeneral.recentFiles.push_front(s);
  if (mTmpGeneral.recentFiles.size() >= mTmpGeneral.recentHistorySize)
    mTmpGeneral.recentFiles.pop_back();

  applySettings();
}

void SettingsManager::addPlugin(const PluginInfo& info)
{
  mTmpPluginSettings.plugins[info.name] = info;
}

std::optional<PluginInfo> SettingsManager::getPlugin(const QString& id) const
{
  if (plugins().plugins.contains(id))
    return plugins().plugins[id];

  return std::nullopt;
}

QVector<maki::SettingField> SettingsManager::getPluginSettings(const QString& id) const
{
  auto plugin = getPlugin(id);
  if (plugin)
    return plugin->settings;

  return {};
}

void SettingsManager::cleanPluginSetting(const QString& id)
{
  maki::removeIf(mPluginSettings.plugins, [&id](const auto& plugin) { return plugin.name == id; });
}

VoidResult SettingsManager::registerSettings(const QString& id, const maki::PluginVersion version, const QString& iconPath,
                                             const QVector<maki::SettingField>& settings)
{
  auto getSetting = [](const QString& key, const QVector<maki::SettingField>& existingSettings) {
    for (const auto& s : existingSettings)
      if (s.getKey() == key)
        return std::optional<maki::SettingField>(s);

    return std::optional<maki::SettingField>();
  };

  QVector<maki::SettingField> incomingSettings = {};
  auto existingPlugin = getPlugin(id);
  if (existingPlugin)
  {
    LOG_INFO("Registering known plugin settings: {}", existingPlugin->name);

    // Make sure the versions are the same
    if (existingPlugin->version != version)
    {
      const auto message = QString(tr("Current: %1 Incoming: %2")).arg(existingPlugin->version.toString(), version.toString());
      if (!maki::warningPrompt(tr("Plugin version mismatch. Replace?"), message))
        return VoidResult();

      // The user confirmed that the version should be replaced
      LOG_WARNING("Versions are different: {}", message);
      existingPlugin->version = version;
    }
    else
    {
      LOG_INFO("Plugin {} versions match: {}", existingPlugin->name, existingPlugin->version.toString());
    }

    // We need to make sure settings that do not exist are removed
    auto existingSettings = existingPlugin->settings;
    for (auto iter = existingSettings.cbegin(); iter != existingSettings.cend();)
    {
      auto current = getSetting(iter->getKey(), settings);
      if (current)
      {
        LOG_DEBUG("Setting {} of {} exists, keeping it", iter->getKey(), id);
        ++iter;
      }
      else
      {
        LOG_DEBUG("Setting {} from {} was removed", iter->getKey(), id);
        iter = existingSettings.erase(iter);
      }
    }

    // Make sure all incoming settings are present in the manager
    for (const auto& setting : settings)
    {
      auto current = getSetting(setting.getKey(), existingSettings);
      if (current)
      {
        if (!current->getType().isValid() || !current->getDefaultValue().isValid())
        {
          LOG_WARNING("Setting {} of {} was corrupted, using incoming value", setting.getKey(), existingPlugin->name);
          incomingSettings << setting;
        }
        else
        {
          LOG_DEBUG("Using existing setting {} from {}", current->getKey(), id);
          incomingSettings << (*current);
        }
      }
      else
      {
        LOG_DEBUG("Setting {} from {} was added", setting.getKey(), id);
        incomingSettings << setting;
      }
    }

    // Update the information
    existingPlugin->version = version;
    existingPlugin->registered = true;
    existingPlugin->settings = incomingSettings;
    existingPlugin->icon = iconPath;
  }
  else
  {
    existingPlugin = PluginInfo{
      .name = id,
      .enabled = true,
      .version = version,
      .settings = settings,
      .icon = iconPath,
      .registered = true,
    };
  }

  // If it is a new plugin, then we must register it
  LOG_DEBUG("Registering plugin \"{}\" settings", id);
  LOG_DEBUG("{}", iconPath);
  addPlugin(*existingPlugin);

  return VoidResult();
}

maki::SettingField SettingsManager::settingFromName(const QVector<maki::SettingField>& settings, const QString& fieldName) const
{
  auto setting = maki::findBy(settings, &maki::SettingField::getKey, fieldName);
  if (setting)
    return *setting;

  return maki::SettingField{};
}
