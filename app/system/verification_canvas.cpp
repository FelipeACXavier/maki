#include "verification_canvas.h"

#include <memory>

#include "flow_info.h"
#include "system/behaviour_canvas.h"

VerificationCanvas::VerificationCanvas(std::shared_ptr<EdgeRouter> router, QObject* parent)
    : BehaviourCanvas(std::make_shared<FlowSaveInfo>(), "", router, parent)
{
}

VerificationCanvas::~VerificationCanvas()
{
  cleanFlow();
}

Types::LibraryTypes VerificationCanvas::type() const
{
  return Types::LibraryTypes::VERIFICATION;
}
