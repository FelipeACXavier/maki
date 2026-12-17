#include "licensing/axiom_licence_dialog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStringList>
#include <QVBoxLayout>

#include "licensing/axiom_licence_manager.h"

namespace maki
{

AxiomLicenceDialog::AxiomLicenceDialog(AxiomLicenceManager* manager, QWidget* parent)
    : QDialog(parent, Qt::Dialog)
    , mManager(manager)
{
  setWindowTitle(tr("Verum Axiom licence"));
  setMinimumWidth(440);
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowModality(Qt::WindowModal);

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(8, 8, 8, 8);
  layout->setSpacing(8);

  auto scrollArea = new QScrollArea(this);
  scrollArea->setWidgetResizable(true);
  scrollArea->setFrameShape(QFrame::NoFrame);
  scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  scrollArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  layout->addWidget(scrollArea);

  auto* contentWidget = new QWidget(this);
  auto* contentLayout = new QVBoxLayout(contentWidget);
  contentLayout->setContentsMargins(8, 8, 8, 8);
  contentLayout->setSpacing(8);
  scrollArea->setWidget(contentWidget);

  auto detailsTitle = new QLabel("Details", contentWidget);
  QFont font = detailsTitle->font();
  font.setPointSizeF(font.pointSizeF() + 2.0);
  font.setWeight(QFont::Bold);
  detailsTitle->setFont(font);
  contentLayout->addWidget(detailsTitle);

  mDetails = new QLabel(contentWidget);
  mDetails->setTextFormat(Qt::PlainText);
  mDetails->setWordWrap(true);
  mDetails->setTextInteractionFlags(Qt::TextSelectableByMouse);
  contentLayout->addWidget(mDetails);

  auto* note = new QLabel("Note", contentWidget);
  QFont noteFont = note->font();
  noteFont.setPointSizeF(noteFont.pointSizeF() + 1.2);
  noteFont.setWeight(QFont::DemiBold);
  note->setFont(noteFont);
  contentLayout->addWidget(note);

  auto* description = new QLabel(tr("Activation opens the Verum website in your browser and sends Axiom's machine identity to Verum. "
                                    "MAKI does not store your account password."),
                                 contentWidget);
  description->setWordWrap(true);
  contentLayout->addWidget(description);

  auto* separator = new QFrame(contentWidget);
  separator->setFrameShape(QFrame::HLine);
  contentLayout->addWidget(separator);

  auto progressTitle = new QLabel("Progress", contentWidget);
  progressTitle->setFont(font);
  contentLayout->addWidget(progressTitle);

  mProgress = new QLabel(contentWidget);
  mProgress->setTextFormat(Qt::PlainText);
  mProgress->setWordWrap(true);
  contentLayout->addWidget(mProgress);
  contentLayout->addStretch(1);

  // Create all the buttons and add them to the bottom, outside the scrollable area
  mActivate = new QPushButton(tr("Activate"), contentWidget);
  mRenew = new QPushButton(tr("Renew"), contentWidget);
  mCheck = new QPushButton(tr("Check licence"), contentWidget);
  mCancel = new QPushButton(tr("Cancel"), contentWidget);

  auto* actions = new QHBoxLayout;
  actions->addWidget(mActivate);
  actions->addWidget(mRenew);
  actions->addWidget(mCheck);
  layout->addLayout(actions);

  auto* bottom = new QDialogButtonBox(QDialogButtonBox::Close, this);
  bottom->addButton(mCancel, QDialogButtonBox::ActionRole);
  layout->addWidget(bottom);

  connect(mActivate, &QPushButton::clicked, manager, &AxiomLicenceManager::activate);
  connect(mRenew, &QPushButton::clicked, manager, &AxiomLicenceManager::renew);
  connect(mCheck, &QPushButton::clicked, manager, &AxiomLicenceManager::checkLicence);
  connect(mCancel, &QPushButton::clicked, manager, &AxiomLicenceManager::cancel);
  connect(bottom, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(this, &QDialog::rejected, manager, &AxiomLicenceManager::cancel);
  connect(manager, &AxiomLicenceManager::statusChanged, this, &AxiomLicenceDialog::updateStatus);
  connect(manager, &AxiomLicenceManager::busyChanged, this, &AxiomLicenceDialog::updateStatus);
  connect(manager, &AxiomLicenceManager::progressChanged, mProgress, &QLabel::setText);
  updateStatus();
}

void AxiomLicenceDialog::updateStatus()
{
  const auto& status = mManager->status();
  QStringList details;
  if (!status.available)
    details << (status.error.isEmpty() ? tr("Licence status has not been checked.") : status.error);
  else
  {
    details << (status.valid ? tr("Licence: valid") : tr("Licence: not valid"));
    if (!status.directory.isEmpty())
      details << tr("Directory: %1").arg(status.directory);
    else
      details << tr("Activation directory: %1").arg(mManager->licenceDirectory());
    if (!status.source.isEmpty())
      details << tr("Source: %1").arg(status.source);
    if (!status.machineName.isEmpty())
      details << tr("Machine: %1").arg(status.machineName);
    if (status.fileExpiry.isValid())
      details << tr("Licence file expires: %1").arg(status.fileExpiry.toLocalTime().toString(Qt::ISODate));
    if (status.expiry.isValid())
      details << tr("Licence expires: %1").arg(status.expiry.toLocalTime().toString(Qt::ISODate));
    // if (!status.valid && !status.error.isEmpty())
    // details << status.error;
    if (!status.valid && status.fingerprint.isEmpty())
      details << tr("Axiom could not identify this machine.");
    else if (!mManager->canActivate())
      details << tr("This licence is managed by the installation or your administrator.");
  }
  mDetails->setText(details.join('\n'));

  const bool busy = mManager->isBusy();
  mActivate->setEnabled(!busy && mManager->canActivate());
  mRenew->setEnabled(!busy && mManager->canRenew());
  mCheck->setEnabled(!busy && !mManager->executable().isEmpty());
  mCancel->setEnabled(busy);
}

}  // namespace maki
