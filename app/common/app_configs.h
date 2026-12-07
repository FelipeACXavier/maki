#pragma once

#include <QColor>
#include <QFont>
#include <QPointF>
#include <QSize>
#include <QString>

namespace Config
{
using namespace Qt::StringLiterals;

/** @brief Configuration constants for the application. */
static const QString ORGANIZATION_NAME = QString("Savant"_L1);  /// Organization name.
static const QString APPLICATION_NAME = QString("MAKI"_L1);     /// Application name.
static const QString VERSION = QString("0.0.1"_L1);             /// Application version.

static const QString MAIN_CANVAS = QString("MainSystemCanvas"_L1);             /// Main canvas identifier.
static const QString MAKI_WEBSITE = "https://felipeacxavier.github.io/maki/";  /// Url to MAKI's documentation

static const int GRID_SIZE = 20;              /// Grid size for the application.
static const int CONNECTOR_RADIUS = 5;        /// Radius of connectors in pixels.
static const qreal MINIMUM_NODE_SIZE = 50;    /// Minimum size of a node.
static const qreal OPACITY_THRESHOLD = 0.25;  /// Opacity threshold for visibility.

static const int MENU_WIDTH = 280;
static const int LONG_LABEL_WIDTH = 85;                                                    /// Width of a controller label
static const int SHORT_LABEL_WIDTH = 75;                                                   /// Width of a controller label
static const int CONTENT_PADDING = 5;                                                      /// Padding around content.
static const int CANVAS_OVERLAY_X_MARGIN = 10;                                             /// X margin for objects that overaly the canvas
static const int CANVAS_OVERLAY_Y_MARGIN = 50;                                             /// Y margin for objects that overaly the canvas
static const int SMALL_BUTTON = 16;                                                        /// Width and height of a small button
static const QSize SMALL_BUTTON_SIZE = {SMALL_BUTTON, SMALL_BUTTON};                       /// Size of a small button
static const int MEDIUM_SMALL_BUTTON = 24;                                                 /// Width and height of a medium button
static const QSize MEDIUM_SMALL_BUTTON_SIZE = {MEDIUM_SMALL_BUTTON, MEDIUM_SMALL_BUTTON};  /// Size of a medium button
static const int MEDIUM_BUTTON = 30;                                                       /// Width and height of a medium button
static const QSize MEDIUM_BUTTON_SIZE = {MEDIUM_BUTTON, MEDIUM_BUTTON};                    /// Size of a medium button
static const QList<QPointF> INITIAL_NODE_POSITIONS = {QPointF{50, 0}, QPointF{600, 0}};    /// Initial positions of the start and end nodes in a flow

extern QColor FOREGROUND;  /// Foreground color.
extern QColor HIGHLIGHT;   /// Highlight color.
extern QColor HOVER;       /// Hover color.

enum class NodeMove
{
  User,
  Relayout,
  Start
};

enum class ControlPosition
{
  Top,
  Bottom,
  Left,
  Right,
  Fixed
};

enum class VisibilityMode
{
  Toggle = 0,
  ForceVisible,
  ForceInvisible
};

enum class NodeCreation
{
  Dropping,
  Pasting,
  Loading,
  Populating,
  Inserting
};
}  // namespace Config

namespace Constants
{
/** @brief Various constants used throughout the application. */
static const QString TMP_CONNECTION_ID = QStringLiteral("tmp_id");                 /// Temporary connection identifier.
static const QString TYPE_NODE = QStringLiteral("application/x-node");             /// MIME type for nodes.
static const QString TYPE_PIXMAP = QStringLiteral("application/x-pixmap");         /// MIME type for pixmaps.
static const QString TYPE_CONFIG = QStringLiteral("application/x-configuration");  /// MIME type for configurations.
static const QString TYPE_NODE_ID = QStringLiteral("application/x-node-id");       /// MIME type for node IDs.
static const QString MAIN_FLOW = "main";
static const QString MAIN_SUB_FLOW = "body";
static const QString EXECUTABLE_BUTTON_DEFAULT_TEXT = "No pipeline";
static const QString EXECUTABLE_BUTTON_ADD_TEXT = "Add new...";

static const qreal CONTROL_POINT_SHIFT = 100;  /// Shift value for control points.
static const int MAXIMUM_LABEL_LINES = 3;

static const QString EMPTY_COMBO = "-";
static const int TOOLTIP_DURATION = 2;
}  // namespace Constants

class Fonts
{
public:
  /** @brief Font constants for the application. */
  static const QFont Main;       /// Main font.
  static const QFont Property;   /// Property font.
  static const QFont Label;      /// Label font.
  static const QFont Hint;       /// Hint font.
  static const QFont SmallTab;   /// Small tab font.
  static const QFont MonoSpace;  /// Monospace font.

  /** @brief Maximum size for fonts. */
  static constexpr float MaxSize = 10000.0;

  /** @brief Base size for fonts. */
  static constexpr float BaseSize = 10.0;

  /** @brief Base factor for font scaling. */
  static constexpr float BaseFactor = 20.0;
};
