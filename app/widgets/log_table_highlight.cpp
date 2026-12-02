#include "log_table_highlight.h"

#include <QAbstractItemView>
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QEvent>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QStyle>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextOption>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <oclero/qlementine.hpp>
#include <utility>

#include "log_table_model.h"

namespace
{
constexpr QLatin1StringView LINK_PREFIX("maki-node:");

const QRegularExpression& nodeIdPattern()
{
  // Braced or unbraced UUIDs, e.g. {6284504f-5fe7-47fd-bfb2-873948ef0001}.
  // We do not make a partly elided UUID clickable.
  static const QRegularExpression regex(QStringLiteral(
    R"((?<![0-9A-Fa-f])(?:\{[0-9A-Fa-f]{8}-(?:[0-9A-Fa-f]{4}-){3}[0-9A-Fa-f]{12}\}|[0-9A-Fa-f]{8}-(?:[0-9A-Fa-f]{4}-){3}[0-9A-Fa-f]{12})(?![0-9A-Fa-f]))"));
  return regex;
}

void formatRange(QTextDocument& document, int start, int length, const QTextCharFormat& format)
{
  QTextCursor cursor(&document);
  cursor.setPosition(start);
  cursor.setPosition(start + length, QTextCursor::KeepAnchor);
  cursor.mergeCharFormat(format);
}
}  // namespace

LogHighlightDelegate::LogHighlightDelegate(QObject* parent)
    : QStyledItemDelegate(parent)
{
}

void LogHighlightDelegate::setSearchText(const QString& text)
{
  mSearchText = text;
}

void LogHighlightDelegate::addExpandedRow(int row)
{
  if (!mExpandedRows.contains(row))
    mExpandedRows.append(row);
}

void LogHighlightDelegate::removeExpandedRow(int row)
{
  mExpandedRows.removeAll(row);
}

bool LogHighlightDelegate::containExpandedRow(int row) const
{
  return mExpandedRows.contains(row);
}

void LogHighlightDelegate::clearExpandedRows()
{
  mExpandedRows.clear();
}

void LogHighlightDelegate::updatePadding(int hPadding, int vPadding)
{
  mExpandedHPadding = hPadding;
  mExpandedVPadding = vPadding;
}

bool LogHighlightDelegate::takeNodeLinkClick()
{
  return std::exchange(mNodeLinkClicked, false);
}

bool LogHighlightDelegate::isExpanded(const QModelIndex& index) const
{
  return index.column() == LogTableModel::MessageColumn && containExpandedRow(index.row());
}

QRect LogHighlightDelegate::textRect(const QStyleOptionViewItem& option) const
{
  const QStyle* style = option.widget ? option.widget->style() : QApplication::style();
  QRect rect = style->subElementRect(QStyle::SE_ItemViewItemText, &option, option.widget);
  rect.adjust(mExpandedHPadding, mExpandedVPadding, -mExpandedHPadding, -mExpandedVPadding);
  return rect;
}

void LogHighlightDelegate::prepareDocument(QTextDocument& document, const QStyleOptionViewItem& option, const QModelIndex& index, int width) const
{
  const bool expanded = isExpanded(index);
  const QString original = index.data(Qt::DisplayRole).toString();
  const QString text = expanded ? original : option.fontMetrics.elidedText(original, option.textElideMode, std::max(0, width));

  // QTextDocument is temporary: no persistent editor/view is created per row.
  document.setUndoRedoEnabled(false);
  document.setDocumentMargin(0);
  document.setDefaultFont(option.font);

  QTextOption textOption;
  textOption.setWrapMode(expanded ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::NoWrap);
  textOption.setAlignment(Qt::AlignLeft);
  document.setDefaultTextOption(textOption);
  document.setPlainText(text);
  document.setTextWidth(std::max(1, width));

  // Preserve the usual item foreground (including selected rows).
  QTextCharFormat normalFormat;
  normalFormat.setForeground(option.palette.color(option.state.testFlag(QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Text));
  formatRange(document, 0, text.size(), normalFormat);

  // Search highlights work on both normal and expanded rows, with or without UUIDs.
  if (!mSearchText.isEmpty())
  {
    QTextCharFormat searchFormat;
    searchFormat.setBackground(option.palette.color(QPalette::Highlight).lighter(150));

    int from = 0;
    while (true)
    {
      const int start = text.indexOf(mSearchText, from, Qt::CaseInsensitive);
      if (start < 0)
        break;
      formatRange(document, start, mSearchText.size(), searchFormat);
      from = start + mSearchText.size();
    }
  }

  // UUID links only in the Message column. Keep all other table cells unchanged.
  if (index.column() != LogTableModel::MessageColumn)
    return;

  auto it = nodeIdPattern().globalMatch(text);
  while (it.hasNext())
  {
    const auto match = it.next();
    QString nodeId = match.captured(0);
    // MAKI's NodeItem identifiers are QUuid::toString() (braced).
    if (!nodeId.startsWith(QLatin1Char('{')))
      nodeId = QString("{%1}").arg(nodeId);

    const auto* style = oclero::qlementine::appStyle();
    const bool selected = option.state & QStyle::State_Selected;
    const QColor linkColor = style ? (selected ? style->theme().primaryColorForeground : style->theme().primaryColor)
                                   : (option.palette.color(selected ? QPalette::HighlightedText : QPalette::Link));

    QTextCharFormat linkFormat;
    linkFormat.setAnchor(true);
    linkFormat.setAnchorHref(LINK_PREFIX + nodeId);
    linkFormat.setForeground(linkColor);
    linkFormat.setFontUnderline(true);
    formatRange(document, match.capturedStart(), match.capturedLength(), linkFormat);
  }
}

QPointF LogHighlightDelegate::documentOrigin(const QRect& rect, const QTextDocument& document, bool expanded) const
{
  const qreal height = document.size().height();
  const qreal offsetY = expanded ? 0.0 : std::max(0.0, (rect.height() - height) / 2.0);
  return QPointF(rect.left(), rect.top() + offsetY);
}

QSize LogHighlightDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
  QSize size = QStyledItemDelegate::sizeHint(option, index);
  if (!isExpanded(index))
    return size;

  QStyleOptionViewItem opt(option);
  initStyleOption(&opt, index);
  QRect rect = textRect(opt);
  int availableWidth = rect.width();
  if (availableWidth <= 0)
    availableWidth = option.rect.width() - 2 * mExpandedHPadding;
  if (availableWidth <= 0)
    availableWidth = 600;

  QTextDocument document;
  prepareDocument(document, opt, index, availableWidth);
  const int height = static_cast<int>(std::ceil(document.size().height())) + 2 * mExpandedVPadding + 2;
  size.setHeight(std::max(size.height(), height));
  return size;
}

void LogHighlightDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
  QStyleOptionViewItem opt(option);
  initStyleOption(&opt, index);

  const QStyle* style = opt.widget ? opt.widget->style() : QApplication::style();
  QStyleOptionViewItem background(opt);
  background.text.clear();
  style->drawControl(QStyle::CE_ItemViewItem, &background, painter, opt.widget);

  const QRect rect = textRect(opt);
  if (rect.width() <= 0 || rect.height() <= 0)
    return;

  QTextDocument document;
  prepareDocument(document, opt, index, rect.width());

  const QPointF origin = documentOrigin(rect, document, isExpanded(index));
  painter->save();
  painter->setClipRect(rect);
  painter->translate(origin);

  QAbstractTextDocumentLayout::PaintContext context;
  context.palette = opt.palette;
  document.documentLayout()->draw(painter, context);

  painter->restore();
}

QString LogHighlightDelegate::nodeIdAt(const QStyleOptionViewItem& option, const QModelIndex& index, const QPointF& point) const
{
  if (!index.isValid() || index.column() != LogTableModel::MessageColumn)
    return {};

  QStyleOptionViewItem opt(option);
  initStyleOption(&opt, index);

  const QRect rect = textRect(opt);
  if (!rect.contains(point.toPoint()) || rect.width() <= 0)
    return {};

  QTextDocument document;
  prepareDocument(document, opt, index, rect.width());
  const QPointF origin = documentOrigin(rect, document, isExpanded(index));
  const QString href = document.documentLayout()->anchorAt(point - origin);
  if (!href.startsWith(LINK_PREFIX))
    return {};

  return href.mid(LINK_PREFIX.size());
}

bool LogHighlightDelegate::editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option, const QModelIndex& index)
{
  if (index.column() != LogTableModel::MessageColumn)
    return QStyledItemDelegate::editorEvent(event, model, option, index);

  if (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease)
  {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    const QString nodeId = nodeIdAt(option, index, mouse->position());

    if (event->type() == QEvent::MouseMove)
    {
      // Optional link cursor; the view has to enable mouse tracking.
      if (auto* view = qobject_cast<const QAbstractItemView*>(option.widget))
      {
        if (nodeId.isEmpty())
          view->viewport()->unsetCursor();
        else
          view->viewport()->setCursor(Qt::PointingHandCursor);
      }
    }
    else if (mouse->button() == Qt::LeftButton && !nodeId.isEmpty())
    {
      // A link activation should not also toggle row expansion in LogTableWidget.
      mNodeLinkClicked = true;
      QTimer::singleShot(0, this, [this]() { mNodeLinkClicked = false; });
      emit nodeIdClicked(nodeId);
      return true;
    }
  }

  return QStyledItemDelegate::editorEvent(event, model, option, index);
}
