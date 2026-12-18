// SettingsManager.h
#pragma once

#include <QApplication>
#include <QObject>
#include <QSettings>
#include <oclero/qlementine.hpp>

#include "result.h"
#include "settings.h"

namespace Config
{
struct ThemeInfo;
}

/**
 * @brief Manages application settings and provides access to them.
 */
class SettingsManager : public QObject
{
  Q_OBJECT

public:
  /**
   * @brief Constructs a new SettingsManager object.
   *
   * @param themeManager Pointer to the ThemeManager.
   * @param parent Parent object.
   */
  explicit SettingsManager(oclero::qlementine::ThemeManager* themeManager, QObject* parent = nullptr);

  /**
   * @brief Gets the general settings.
   *
   * @return GeneralSettings The current general settings.
   */
  GeneralSettings general() const;

  /**
   * @brief Gets the appearance settings.
   *
   * @return AppearanceSettings The current appearance settings.
   */
  AppearanceSettings appearance() const;

  /**
   * @brief Gets the generation settings.
   *
   * @return GenerationSettings The current generation settings.
   */
  GenerationSettings generation() const;

  /**
   * @brief Applies the current temporary settings to the permanent settings and emits a signal indicating that settings have changed.
   *
   * This function is called to save any changes made during the user interface session. It copies the temporary settings to their corresponding
   * permanent settings, and then calls save() to persist these changes to storage.
   */
  VoidResult applySettings();

  /**
   * @brief Sets the general settings.
   *
   * @param s The new general settings.
   */
  void setGeneral(const GeneralSettings& s);

  /**
   * @brief Sets the appearance settings.
   *
   * @param s The new appearance settings.
   */
  void setAppearance(const AppearanceSettings& s);

  /**
   * @brief Sets the generation settings.
   *
   * @param s The new generation settings.
   */
  void setGeneration(const GenerationSettings& s);

  /**
   * @brief Loads settings from a file.
   */
  void load();

  /**
   * @brief Saves settings to a file.
   */
  VoidResult save();

  /**
   * @brief Gets the list of available themes.
   *
   * @return std::vector<oclero::qlementine::Theme> List of available themes.
   */
  std::vector<oclero::qlementine::Theme> availableThemes() const;

  /**
   * @brief Get a theme based on its metadata name
   *
   * @return In case the theme exists, it is returned. Otherwise Result is set to Failed
   */
  Result<oclero::qlementine::Theme> themeByName(const QString& themeName) const;

  /**
   * @brief Handles a theme creation event.
   *
   * @param themePath Path to the created theme.
   */
  void themeCreated(const QString& themePath);

signals:
  /**
   * @brief Emitted when settings change.
   */
  void settingsChanged();

public slots:
  /**
   * @brief Adds a file to the recent files list.
   *
   * @param s Path to the file.
   */
  void addRecentFile(const QString& s);

private:
  QString mSettingsPath;           /// Application settings file.
  GeneralSettings mGeneral;        /// Current general settings.
  AppearanceSettings mAppearance;  /// Current appearance settings.
  GenerationSettings mGeneration;  /// Current generation settings.

  /// Temporaty copies until apply is called
  GeneralSettings mTmpGeneral;
  AppearanceSettings mTmpAppearance;
  GenerationSettings mTmpGeneration;

  oclero::qlementine::ThemeManager* mThemeManager;  /// Pointer to the ThemeManager.

  VoidResult migrateLegacySettings();
};
