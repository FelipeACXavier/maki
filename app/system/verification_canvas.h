#pragma once

#include "behaviour_canvas.h"

class VerificationCanvas : public BehaviourCanvas
{
  Q_OBJECT
public:
  VerificationCanvas(std::shared_ptr<EdgeRouter> router, QObject* parent = nullptr);
  ~VerificationCanvas();

  Types::LibraryTypes type() const override;
};
