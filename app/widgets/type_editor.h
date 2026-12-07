#pragma once

#include <QCompleter>
#include <QWidget>

#include "typing/types.h"

class QAction;
class QComboBox;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QMouseEvent;

namespace koda::types
{
class TypeReference;
struct QualifiedName;
struct TypeDefinition;
struct FieldDefinition;
}  // namespace koda::types

namespace maki
{

class StringWidget;
struct WidgetAlignment;

class TypeEditor : public QWidget
{
  Q_OBJECT

public:
  explicit TypeEditor(QWidget* parent = nullptr);

  void focusCurrentEditor();

signals:
  void requestFocus();

public slots:
  // Type management
  void createRecord();
  void createEnum();
  void createAlias();

private slots:
  void removeCurrentType();
  void applyChanges();

  // Selection
  void currentTypeChanged(QTreeWidgetItem* current, QTreeWidgetItem* previous);

  // Record editor
  void removeField();

  // Enum editor
  void addEnumValue(const QString& defaultName, const QString& defaultValue);
  void removeEnumValue();

  // Registry
  void reloadTypes();

  void exportAsJson();
  void importFromJson();

protected:
  bool eventFilter(QObject* object, QEvent* event);

private:
  enum class EditorPage
  {
    None = 0,
    Builtin,
    Record,
    Enum,
    Alias
  };

  enum TreeRole
  {
    QualifiedNameRole = Qt::UserRole,
    IdRole = Qt::UserRole + 1,
    RootIdRole = Qt::UserRole + 2,
  };

  QTreeWidget* mTypeTree = nullptr;

  QPushButton* mAddButton = nullptr;
  QPushButton* mDeleteButton = nullptr;
  QPushButton* mApplyButton = nullptr;
  QPushButton* mExportButton = nullptr;
  QPushButton* mImportButton = nullptr;

  QStackedWidget* mEditorStack = nullptr;

  QTableWidget* mFieldsTable = nullptr;
  QPushButton* mAddFieldButton = nullptr;
  QPushButton* mRemoveFieldButton = nullptr;

  QComboBox* mEnumBackingCombo = nullptr;
  QTableWidget* mEnumTable = nullptr;
  QPushButton* mAddEnumValueButton = nullptr;
  QPushButton* mRemoveEnumValueButton = nullptr;

  QString mSelectedId;
  bool mSelectedBuiltin = false;
  bool mReloading = false;

  void buildUi();
  QWidget* createBuiltinPage();
  QWidget* createRecordPage();
  QWidget* createEnumPage();
  QWidget* createAliasPage();

  void clearEditor();
  void showDefinition(const koda::types::TypeDefinition& definition);
  koda::types::TypeDefinition readDefinitionFromUi() const;

  std::string createUniqueTypeName(const std::string& baseName) const;

  QTreeWidgetItem* findTreeItemById(const QString& id) const;
  QTreeWidgetItem* findTreeItemByName(const QString& qualifiedName) const;
  QTreeWidgetItem* findItemByRole(QTreeWidgetItem* parent, int role, const QVariant& value) const;

  void selectType(const QString& qualifiedName);

  void addField(const QString& defaultName, const koda::types::FieldDefinition& field);

  QTableWidget* createTable(QWidget* parent, const QStringList& headers);
  void adjustTableHeight(QTableWidget* table);
  void createDefinition(const koda::types::TypeDefinition& definition);
  maki::StringWidget* createNamespaceEdit(const maki::WidgetAlignment& alignment, QWidget* parent) const;
  QIcon typeToIcon(const koda::types::TypeDefinition& type) const;

  void populateEnumKind(QComboBox* widget) const;
  void populateExtentKind(QComboBox* widget, const koda::types::QualifiedName* currentName = nullptr) const;

  void validateEnumValues();
  bool validateEnumValue(int row);
  bool isValidEnumValue(const QString& value, koda::types::EnumUnderlyingKind type) const;
};

}  // namespace maki
