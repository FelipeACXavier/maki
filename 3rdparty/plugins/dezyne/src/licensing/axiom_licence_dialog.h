#pragma once

#include <QDialog>

class QLabel;
class QPushButton;

namespace maki
{
class AxiomLicenceManager;

// A small independent dialog, so the existing MAKI settings interface does
// not need support for custom widgets or non-persistent action buttons.
class AxiomLicenceDialog final : public QDialog
{
  Q_OBJECT

public:
  explicit AxiomLicenceDialog(AxiomLicenceManager* manager, QWidget* parent = nullptr);

private slots:
  void updateStatus();

private:
  AxiomLicenceManager* mManager;
  QLabel* mDetails;
  QLabel* mProgress;
  QPushButton* mActivate;
  QPushButton* mRenew;
  QPushButton* mCheck;
  QPushButton* mCancel;
};

}  // namespace maki
