#pragma once

#include <QStyledItemDelegate>
#include <QVector>

class QTextDocument;

// Draws searchable log messages and link-like node UUIDs without creating
// a QWidget or QTextBrowser for every row of the table.
class LogHighlightDelegate : public QStyledItemDelegate
{
  Q_OBJECT

public:
  explicit LogHighlightDelegate(QObject* parent = nullptr);

  void setSearchText(const QString& text);
  void addExpandedRow(int row);
  void removeExpandedRow(int row);
  bool containExpandedRow(int row) const;
  void clearExpandedRows();
  void updatePadding(int hPadding, int vPadding);
  bool takeNodeLinkClick();

  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
  bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option, const QModelIndex& index) override;

signals:
  void nodeIdClicked(const QString& nodeId);

private:
  QRect textRect(const QStyleOptionViewItem& option) const;
  bool isExpanded(const QModelIndex& index) const;
  void prepareDocument(QTextDocument& document, const QStyleOptionViewItem& option, const QModelIndex& index, int width) const;
  QPointF documentOrigin(const QRect& rect, const QTextDocument& document, bool expanded) const;
  QString nodeIdAt(const QStyleOptionViewItem& option, const QModelIndex& index, const QPointF& point) const;

  QString mSearchText;
  QVector<int> mExpandedRows;
  int mExpandedHPadding = 4;
  int mExpandedVPadding = 7;
  bool mNodeLinkClicked = false;
};
