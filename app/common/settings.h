#pragma once

#include <QApplication>
#include <QString>
#include <QVector>
#include <oclero/qlementine.hpp>

#include "app_paths.h"

/**
 * @brief Holds general application settings.
 */
struct GeneralSettings
{
  bool restoreLastSession = true;           /// Whether to restore the last session on startup.
  bool autosaveEnabled = true;              /// Whether autosave is enabled.
  int autosaveIntervalMinutes = 5;          /// Interval for autosave in minutes.
  bool confirmOnCloseWithExecution = true;  /// Whether to confirm close with execution.
  bool enableDebugLogs = true;              /// Whether debug logs are enabled.
  int maximumLogHistory = 2000;             /// How many rows to keep in the log table
  int showLogLine = false;                  /// Whether to show the line column in the log table
  int showLogFile = false;                  /// Whether to show the file column in the log table
  int notificationFadeTime = 3000;          /// How long the notifications should be shown before fading
  int persistentNotifications = false;      /// Whether notifications should be persistent
  int recentHistorySize = 10;               /// Size of the recent history list.
  bool showCombinedLogs = false;            /// Display plugin logs in the application log.
  bool showWelcomeMessage = true;           /// Whether to show the welcome message.
  bool showTourOnStart = true;              /// Whether to show the welcome message.
  QVector<QString> recentFiles = {};        /// List of recent files.
  QString lastOpenFileDir = "";             /// Directory of the last opened file.
  QString language = "en_US";               /// Application language.

  bool operator!=(const GeneralSettings& s) const;
};

/**
 * @brief Holds appearance settings.
 */
struct AppearanceSettings
{
  QString theme = "Dark";               /// Current theme.
  int uiScalePercent = 100;             /// UI scale percentage.
  bool showCanvasGrid = true;           /// Whether to show the canvas grid.
  bool nativeMenuBar = false;           /// Whether to use the native menu bar.
  int nodeCornerRadius = 8;             /// Node corner radius.
  bool startLogFilterExpanded = true;   /// Start the log table filters collapsed or expanded.
  oclero::qlementine::Theme themeVars;  /// Theme variables.
  int numberOfColumns = 2;              /// The number of columns to use in the node paletter
  int numberOfColumnsTask = 2;          /// The number of columns to use in the task node
  int edgeShape = 0;                    /// The shape of the transition arrows

  bool operator!=(const AppearanceSettings& s) const;
};

/**
 * @brief Holds generation settings.
 */
struct GenerationSettings
{
  QString generationDir = QCoreApplication::applicationDirPath() + "/generation";  /// Directory for generated files.
  QStringList pluginSearchPaths = {AppPaths::pluginSearchPaths()};                 /// Paths to search for plugins.
  bool focusOnVerification = true;
  bool focusOnSimulation = true;
  bool focusOnError = true;
  bool focusOnMonitoring = true;

  bool operator!=(const GenerationSettings& s) const;
};
