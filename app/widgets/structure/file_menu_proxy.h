#pragma once

#include <QFileInfo>
#include <QFileSystemModel>
#include <QIcon>
#include <QMimeDatabase>
#include <QSortFilterProxyModel>

class FileTypeProxyModel : public QSortFilterProxyModel
{
public:
  using QSortFilterProxyModel::QSortFilterProxyModel;

  QVariant data(const QModelIndex& index, int role) const override
  {
    const auto* fsModel = qobject_cast<const QFileSystemModel*>(sourceModel());

    if (!fsModel || !index.isValid())
      return QSortFilterProxyModel::data(index, role);

    const QModelIndex sourceIndex = mapToSource(index);
    const QFileInfo info = fsModel->fileInfo(sourceIndex);

    // Use system icons for the name column.
    if (role == Qt::DecorationRole && index.column() == 0)
    {
      if (info.isDir())
      {
        const QIcon icon = QIcon::fromTheme("folder");
        if (!icon.isNull())
          return icon;
      }
      else
      {
        // const QString ext = info.suffix().toLower();
        // if (ext == "kd")
        //   return QIcon(":/icons/koda.svg");
        // if (ext == "dzn")
        //   return QIcon(":/icons/dezyne.svg");

        // Try the specific MIME-type icon.
        const auto mime = mMimeDatabase.mimeTypeForFile(info, QMimeDatabase::MatchExtension);
        QIcon icon = QIcon::fromTheme(mime.iconName());
        // Fall back to the generic MIME-type icon.
        if (icon.isNull())
          icon = QIcon::fromTheme(mime.genericIconName());

        if (!icon.isNull())
          return icon;
      }
    }

    // Display the file extension in the type column.
    if (role == Qt::DisplayRole && index.column() == 2)
    {
      if (info.isDir())
        return QStringLiteral("dir");

      return info.suffix().toLower();
    }

    // Preserve the default behaviour, including fallback icons.
    return QSortFilterProxyModel::data(index, role);
  }

  bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override
  {
    QModelIndex index = sourceModel()->index(sourceRow, 0, sourceParent);
    if (!index.isValid())
      return false;

    auto* fsModel = qobject_cast<QFileSystemModel*>(sourceModel());
    if (!fsModel)
      return true;

    QFileInfo info = fsModel->fileInfo(index);

    // Always keep directories visible so the user can navigate
    if (info.isDir())
      return true;

#ifdef DEV_BUILD
    return true;
#else
    return mAllowedExtensions.contains(info.suffix().toLower());
#endif
  }

protected:
  bool lessThan(const QModelIndex& sourceLeft, const QModelIndex& sourceRight) const override
  {
    const auto* fsModel = qobject_cast<const QFileSystemModel*>(sourceModel());
    if (!fsModel)
      return QSortFilterProxyModel::lessThan(sourceLeft, sourceRight);

    const bool leftIsDir = fsModel->isDir(sourceLeft);
    const bool rightIsDir = fsModel->isDir(sourceRight);

    // Always display directories before files,
    // regardless of the current sorting order.
    if (leftIsDir != rightIsDir)
      return sortOrder() == Qt::AscendingOrder ? leftIsDir : rightIsDir;

    // Preserve the default sorting behaviour within each group.
    return QSortFilterProxyModel::lessThan(sourceLeft, sourceRight);
  }

private:
  QMimeDatabase mMimeDatabase;
  QSet<QString> mAllowedExtensions = {"h", "hh", "c", "cpp", "txt", "py", "cc", "dzn", "kd"};
};
