#include "settings_manager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>

#include "app_paths.h"
#include "common/app_configs.h"
#include "logging.h"
#include "macros.h"
#include "oclero/qlementine/style/Theme.hpp"
#include "result.h"

#define LOAD_SETTING(MEMBER, FIELD, TYPE)                            \
  do                                                                 \
  {                                                                  \
    auto tmp##FIELD = mSettings.value("" #FIELD, MEMBER.FIELD);      \
    if (!tmp##FIELD.isValid())                                       \
    {                                                                \
      LOG_ERROR("Settings are corrupted field is invalid: " #FIELD); \
      break;                                                         \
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
    , mSettingsPath(QDir(AppPaths::userConfigDir()).filePath("settings.ini"))
    , mThemeManager(themeManager)
{
  if (!QDir().mkpath(AppPaths::userConfigDir()))
    LOG_WARNING("Could not create MAKI configuration directory");

  LOG_WARN_ON_FAILURE(migrateLegacySettings());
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
  QSettings mSettings(mSettingsPath, QSettings::IniFormat);
  LOG_DEBUG("Loading from: {}", mSettings.fileName());
  mSettings.beginGroup("General");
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
  LOAD_SETTING(mGeneral, showCombinedLogs, Bool);
  LOAD_SETTING(mGeneral, showTourOnStart, Bool);
  LOAD_SETTING(mGeneral, language, String);
  LOAD_SETTING(mGeneral, lastOpenFileDir, String);

  mSettings.beginGroup("RecentFiles");
  // QSettings sorts key strings lexically, so collect numeric indices first.
  QMap<int, QString> orderedFiles;
  for (const auto& key : mSettings.childKeys())
  {
    bool ok = false;
    const auto index = key.toInt(&ok);
    const auto file = mSettings.value(key).toString();
    if (ok && index >= 0 && !file.isEmpty())
      orderedFiles.insert(index, file);
  }
  mGeneral.recentFiles = orderedFiles.values();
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

  // Make sure the tmps are up to date
  mTmpGeneral = mGeneral;
  mTmpAppearance = mAppearance;
  mTmpGeneration = mGeneration;
}

VoidResult SettingsManager::save()
{
  QSettings mSettings(mSettingsPath, QSettings::IniFormat);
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
  SAVE_SETTING(mGeneral, showCombinedLogs);
  SAVE_SETTING(mGeneral, showTourOnStart);
  SAVE_SETTING(mGeneral, language);
  SAVE_SETTING(mGeneral, lastOpenFileDir);
  mSettings.beginGroup("RecentFiles");
  mSettings.remove(QString());  // Remove obsolete entries when history shrinks.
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

  mSettings.sync();
  if (mSettings.status() != QSettings::NoError)
    return VoidResult::Failed("Could not save MAKI settings: {}", mSettings.fileName());
  return VoidResult();
}

VoidResult SettingsManager::applySettings()
{
  if (!(mGeneral != mTmpGeneral) && !(mGeneration != mTmpGeneration) && !(mAppearance != mTmpAppearance))
    return VoidResult();

  const auto oldGeneral = mGeneral;
  const auto oldGeneration = mGeneration;
  const auto oldAppearance = mAppearance;
  mGeneral = mTmpGeneral;
  mGeneration = mTmpGeneration;
  mAppearance = mTmpAppearance;
  const auto saved = save();
  if (!saved)
  {
    mGeneral = oldGeneral;
    mGeneration = oldGeneration;
    mAppearance = oldAppearance;
    mTmpGeneral = oldGeneral;
    mTmpGeneration = oldGeneration;
    mTmpAppearance = oldAppearance;
    return saved;
  }
  emit settingsChanged();
  return VoidResult();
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

void SettingsManager::addRecentFile(const QString& s)
{
  // Check if the file was already added so we fix the order
  if (mTmpGeneral.recentFiles.contains(s))
    mTmpGeneral.recentFiles.removeIf([s](const QString& file) { return file == s; });

  mTmpGeneral.recentFiles.push_front(s);
  while (mTmpGeneral.recentFiles.size() > qMax(0, mTmpGeneral.recentHistorySize))
    mTmpGeneral.recentFiles.pop_back();

  LOG_WARN_ON_FAILURE(applySettings());
}

VoidResult SettingsManager::migrateLegacySettings()
{
  QSettings mSettings(mSettingsPath, QSettings::IniFormat);
  if (mSettings.value("Migration/legacyImported", false).toBool())
    return VoidResult();

  QSettings legacy(Config::ORGANIZATION_NAME, Config::APPLICATION_NAME);
  for (const auto& key : legacy.allKeys())
    if ((key.startsWith("General/") || key.startsWith("Appearance/") || key.startsWith("Generation/")) && !mSettings.contains(key))
      mSettings.setValue(key, legacy.value(key));
  if (legacy.contains("Plugins/showCombinedLogs") && !mSettings.contains("General/showCombinedLogs"))
    mSettings.setValue("General/showCombinedLogs", legacy.value("Plugins/showCombinedLogs"));

  if (legacy.status() != QSettings::NoError)
    return VoidResult::Failed("Could not read legacy MAKI settings");
  // Do not delete the old file; the plugin stores migrate separately on discovery.
  mSettings.setValue("Migration/legacyImported", true);
  mSettings.sync();
  if (mSettings.status() != QSettings::NoError)
    return VoidResult::Failed("Could not migrate MAKI settings");
  return VoidResult();
}
