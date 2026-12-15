#include "mission_parameter_widget.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "../dialogs/type_value_dialog.h"
#include "app_configs.h"
#include "document/save_info.h"
#include "macros.h"
#include "style_helpers.h"
#include "typing/helpers.h"

namespace maki
{

MissionParameterWidget::MissionParameterWidget(QWidget* parent)
    : QWidget(parent)
{
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING);

  // ------------------------------------------------------
  // Table
  mTable = new QTableWidget(this);
  mTable->setColumnCount(4);
  mTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  mTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  mTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
  mTable->setHorizontalHeaderLabels({"Name", "Type", "Value", ""});
  mTable->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

  mTable->verticalHeader()->hide();
  mTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
  mTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  mTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  mTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);

  // ------------------------------------------------------
  // Separator
  auto* line = new QFrame(this);
  line->setFrameShape(QFrame::HLine);

  // ------------------------------------------------------
  // Buttons
  auto* browserButtons = new QHBoxLayout();
  auto* addButton = new QPushButton(this);
  addButton->setFixedSize(Config::MEDIUM_BUTTON_SIZE);
  addButton->setIcon(iconFromTheme("plus"));

  auto* removeButton = new QPushButton(this);
  removeButton->setFixedSize(Config::MEDIUM_BUTTON_SIZE);
  removeButton->setIcon(iconFromTheme("minus"));

  connect(addButton, &QPushButton::clicked, this, [this]() { addParameter(); });
  connect(removeButton, &QPushButton::clicked, this, &MissionParameterWidget::removeParameter);

  browserButtons->addWidget(addButton);
  browserButtons->addWidget(removeButton);
  browserButtons->addStretch();

  layout->addWidget(mTable);
  layout->addStretch();
  layout->addWidget(line);
  layout->addLayout(browserButtons);
}

void MissionParameterWidget::setParameters(QVector<MissionParameter> parameters)
{
  SaveInfo::instance().setParameters(parameters);
  rebuildTable();
}

void MissionParameterWidget::documentUpdated()
{
  rebuildTable();
}

void MissionParameterWidget::rebuildTable()
{
  mTable->setRowCount(0);

  for (int i = 0; i < SaveInfo::instance().missionParameters().size(); ++i)
  {
    const auto& parameter = SaveInfo::instance().getParameter(i);
    LOG_DEBUG("Adding parameter to table: {}", parameter.value.toReadable());
    const int row = mTable->rowCount();
    mTable->insertRow(row);

    mTable->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(parameter.name)));
    mTable->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(parameter.type.toString())));
    mTable->setItem(row, 2, new QTableWidgetItem(parameter.value.toReadable()));

    auto* container = new QWidget(mTable);
    auto* edit = new QPushButton(container);
    edit->setFixedSize(Config::MEDIUM_BUTTON_SIZE);
    edit->setIcon(iconFromTheme("document-edit"));
    connect(edit, &QPushButton::clicked, this, [this, i]() { editParameter(i); });

    auto containerLayout = new QVBoxLayout(container);
    containerLayout->setContentsMargins(0, 0, 0, 0);
    containerLayout->setAlignment(Qt::AlignVCenter | Qt::AlignCenter);
    containerLayout->addWidget(edit);

    mTable->setCellWidget(row, 3, container);
  }
}

void MissionParameterWidget::addParameter()
{
  // We only set the id once
  MissionParameter parameter;
  parameter.id = koda::types::makeUuid();

  TypeValueDialog dialog(tr("Add mission parameter"), parameter, this);
  if (dialog.exec() != QDialog::Accepted)
    return;

  LOG_WARN_ON_FAILURE(addParameter(dialog.getParameter()));
}

VoidResult MissionParameterWidget::addParameter(const maki::MissionParameter& parameter)
{
  if (!parameter.gettype().isValid())
    return VoidResult::Failed("Tried to set parameter with no type");
  if (parameter.getid().isEmpty())
    return VoidResult::Failed("Tried to set parameter with no id");
  if (parameter.getname().isEmpty())
    return VoidResult::Failed("Tried to set parameter with no name");

  for (const auto& existing : SaveInfo::instance().missionParameters())
  {
    if (existing.id == parameter.id)
      return VoidResult::Failed("Mission parameter ID already exists");
    if (existing.name == parameter.name)
      return VoidResult::Failed("Mission parameter '{}' already exists", parameter.name);
  }

  LOG_DEBUG("Adding parameter: {}", parameter.value.toReadable());
  SaveInfo::instance().addParameter(parameter);
  rebuildTable();
  emit parametersChanged();

  return VoidResult();
}

void MissionParameterWidget::editParameter(const QString& parameterId)
{
  for (int i = 0; i < SaveInfo::instance().missionParameters().size(); ++i)
  {
    const auto& param = SaveInfo::instance().getParameter(i);
    if (param.name != parameterId)
      continue;

    editParameter(i);
    break;
  }
}

void MissionParameterWidget::editParameter(int index)
{
  if (index >= SaveInfo::instance().missionParameters().size())
    return;

  const auto& parameter = SaveInfo::instance().getParameter(index);

  TypeValueDialog dialog(tr("Edit ") + QString::fromStdString(parameter.name), parameter, this);
  if (dialog.exec() != QDialog::Accepted)
    return;

  auto newParam = dialog.getParameter();
  if (newParam.type.isValid())
    SaveInfo::instance().setParameter(index, newParam);
  else
    SaveInfo::instance().removeParameter(parameter);

  rebuildTable();
  emit parametersChanged();
}

void MissionParameterWidget::removeParameter()
{
  auto applied = maki::applyOnSortedTable(mTable, [this](const auto& row) {
    SaveInfo::instance().removeParameter(*(SaveInfo::instance().missionParameters().begin() + row));
    mTable->removeRow(row);
  });

  if (applied)
    emit parametersChanged();
}

}  // namespace maki
