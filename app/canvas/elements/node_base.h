#pragma once

#include <QFont>
#include <QFontMetrics>
#include <QGraphicsItem>
#include <QGraphicsSvgItem>
#include <QString>

#include "app_configs.h"
#include "config.h"
#include "ids.h"
#include "settings.h"

/**
 * @brief Base class for all graphical nodes.
 */
class NodeBase : public QGraphicsItem
{
public:
  enum
  {
    Type = Types::BASE_NODE
  };

  /**
   * @brief Constructs a new NodeBase instance.
   *
   * @param id Unique identifier for the node.
   * @param nodeId Identifier of the node within its type.
   * @param config Configuration settings for the node.
   * @param parent Parent QGraphicsItem.
   */
  explicit NodeBase(const QString& id, const QString& nodeId, std::shared_ptr<NodeConfig> config, QGraphicsItem* parent);

  /**
   * @brief Destructor.
   */
  virtual ~NodeBase();

  /**
   * @brief Retrieves the unique identifier of the node.
   *
   * @return The unique identifier.
   */
  QString id() const;

  /**
   * @brief Returns the type of the node.
   *
   * @return The type of the node.
   */
  virtual int type() const override;

  /**
   * @brief Retrieves the identifier of the node within its type.
   *
   * @return The identifier of the node within its type.
   */
  virtual QString nodeId() const;

  /**
   * @brief Retrieves the configuration settings for the node.
   *
   * @return The configuration settings.
   */
  std::shared_ptr<NodeConfig> config() const;

  /**
   * @brief Returns the bounding rectangle of the node.
   *
   * @return The bounding rectangle.
   */
  virtual QRectF boundingRect() const override;

  /**
   * @brief Returns the bounding rectangle of the label.
   *
   * @return The bounding rectangle of the label.
   */
  virtual QRectF labelBoundingRect() const;

  virtual QRectF nodeRect() const;
  virtual QRectF extraBoundingRect() const;

  /**
   * @brief Returns the scaled rectangle of the node.
   *
   * @return The scaled rectangle.
   */
  virtual QRectF scaledRect() const;

  /**
   * @brief Returns the drawing rectangle based on the input rectangle.
   *
   * @param input Input rectangle.
   * @return The drawing rectangle.
   */
  virtual QRectF drawingRect(const QRectF& input) const;

  /**
   * @brief Returns the node shape as a QPainterPath.
   *
   * @param bounds Bounding rectangle of the node.
   * @return The node shape.
   */
  virtual QPainterPath nodeShape(const QRectF& bounds) const;

  QPainterPath geometricBodyOutlinePath(const QRectF& drawingBounds) const;

  /**
   * @brief Paints the node using the provided painter.
   *
   * @param bounds Bounding rectangle of the node.
   * @param background Background color for the node.
   * @param text Text pen for the label.
   * @param painter Painter to use for drawing.
   */
  void paintNode(const QRectF& bounds, const QColor& background, const QPen& text, QPainter* painter);
  void paintNodeBody(const QRectF& bounds, QPainter* painter);

  /**
   * @brief Retrieves the pixmap of the node.
   *
   * @return The pixmap of the node.
   */
  virtual QPixmap nodePixmap() const;

  /**
   * @brief Retrieves the icon path of the node.
   *
   * @return The icon path of the node.
   */
  virtual QString nodeIcon() const;

  /**
   * @brief Toggles the visibility of the label.
   */
  virtual void toggleLabelVisibility(Config::VisibilityMode visibility = Config::VisibilityMode::Toggle);
  bool isLabelVisible() const;

  /**
   * @brief Update the node on setting change
   */
  virtual void settingsChanged(const AppearanceSettings& appearance);

  qreal maximumLabelHeight() const;
  static qreal maximumLabelHeight(const QFontMetricsF& metrics);
  static qreal maximumLabelHeight(const QFont& font);
  static QFont labelFontForSize(qreal nodeSize);

protected:
  std::shared_ptr<NodeConfig> mConfig;  /// Configuration settings for the node.

  QString mIconPath = "";                 /// Path to the icon image.
  QGraphicsSvgItem* mIconItem = nullptr;  /// Pointer to the SVG icon item.
  QSvgRenderer* mRenderer;
  mutable QPainterPath mSvgOutlineCachePath{};
  mutable QString mSvgOutlineCacheKey{};
  mutable QRectF mSvgOutlineCacheTarget{};

  QRectF shapeSvgTargetRect(const QSvgRenderer* renderer, const QRectF& drawingBounds) const;
  QPainterPath svgSilhouetteOutlinePath(QSvgRenderer* renderer, const QRectF& drawingBounds) const;

  void paintSelectionOutline(QPainter* painter, const QPen& text, const QRectF& bounds) const;

  QFont labelFont() const;
  void setRenderer(const QString& iconPath);

  /**
   * @brief Sets the icon for the node.
   *
   * @param path Path to the icon image.
   * @param iconColor Color of the icon.
   */
  virtual void setIcon(const QString& path, const QColor& iconColor);

  /**
   * @brief Sets the label text and font size.
   *
   * @param name The label text.
   * @param fontSize Font size for the label.
   */
  virtual void setLabel(const QString& name, qreal fontSize);

  /**
   * @brief Sets the label text.
   *
   * @param name The label text.
   */
  virtual void setLabelName(const QString& name);

  /**
   * @brief Sets the font size and bounding size for the label.
   *
   * @param fontSize Font size for the label.
   * @param boundingSize Bounding size for the label.
   */
  virtual void setLabelSize(qreal fontSize);

  /**
   * @brief Paints the label using the provided painter.
   *
   * @param painter Painter to use for drawing.
   * @param area Area to paint the label in.
   */
  virtual void paintLabel(QPainter* painter, const QRectF& area, const QPen& pen, bool elide = false) const;

  /**
   * @brief Called by children after setup to fix size
   */
  virtual void initializeNodeSize();

private:
  const QString mId;     /// Unique identifier of the node.
  const QRectF mBounds;  /// Bounding rectangle of the node.

  QString mLabelText;
  QFont mLabelFont;
  QFontMetricsF mLabelMetrics;
  bool mPaintLabel = true;
  QRectF mScaledBounds;  /// Scaled bounding rectangle of the node.

  /**
   * @brief Computes the scale factor for the node.
   *
   * @return The computed scale factor.
   */
  qreal computeScaleFactor() const;

  QString labelText() const;
};
