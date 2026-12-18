#include "settings.h"

#include "logging.h"
#include "macros.h"

bool GeneralSettings::operator!=(const GeneralSettings& s) const
{
  return restoreLastSession != s.restoreLastSession || autosaveEnabled != s.autosaveEnabled || autosaveIntervalMinutes != s.autosaveIntervalMinutes ||
         confirmOnCloseWithExecution != s.confirmOnCloseWithExecution || enableDebugLogs != s.enableDebugLogs || recentHistorySize != s.recentHistorySize ||
         recentFiles != s.recentFiles || showWelcomeMessage != s.showWelcomeMessage || lastOpenFileDir != s.lastOpenFileDir || language != s.language ||
         maximumLogHistory != s.maximumLogHistory || showTourOnStart != s.showTourOnStart || showLogFile != s.showLogFile || showLogLine != s.showLogLine ||
         notificationFadeTime != s.notificationFadeTime || persistentNotifications != s.persistentNotifications || showCombinedLogs != s.showCombinedLogs;
}

bool AppearanceSettings::operator!=(const AppearanceSettings& s) const
{
  return theme != s.theme || uiScalePercent != s.uiScalePercent || showCanvasGrid != s.showCanvasGrid || nativeMenuBar != s.nativeMenuBar ||
         nodeCornerRadius != s.nodeCornerRadius || themeVars != s.themeVars || startLogFilterExpanded != s.startLogFilterExpanded ||
         numberOfColumns != s.numberOfColumns || edgeShape != s.edgeShape || numberOfColumnsTask != s.numberOfColumnsTask;
}

bool GenerationSettings::operator!=(const GenerationSettings& s) const
{
  return generationDir != s.generationDir || pluginSearchPaths != s.pluginSearchPaths || focusOnVerification != s.focusOnVerification ||
         focusOnSimulation != s.focusOnSimulation || focusOnError != s.focusOnError || focusOnMonitoring != s.focusOnMonitoring;
}
