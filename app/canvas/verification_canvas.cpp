#include "verification_canvas.h"

#include <memory>

#include "canvas/behaviour_canvas.h"
#include "canvas/canvas_view.h"
#include "document/flow_info.h"
#include "widgets/controls/pipeline_data_widget.h"

VerificationCanvas::VerificationCanvas(std::shared_ptr<FlowSaveInfo> storage, const QString& ownerId, std::shared_ptr<EdgeRouter> router, QObject* parent)
    : BehaviourCanvas(storage, ownerId, router, parent)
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

QString VerificationCanvas::requestCreateNode(NodeSaveInfo info, Config::NodeCreation creation)
{
  LOG_DEBUG("VerificationCanvas::requestCreateNode: {}", info.getnodeId());

  // The model must know the ID before it is inserted.
  if (info.getid().isEmpty())
    info.setId(QUuid::createUuid().toString());

  const QString id = info.getid();
  mPendingCreations.insert(id, creation);
  auto storage = std::make_shared<NodeSaveInfo>(info);

  SaveInfo::instance().addNodeToVerificationProperty(mFlow->id(), storage, creation);
  return id;
}

void VerificationCanvas::requestRemoveNode(NodeSaveInfo info)
{
  if (auto flow = SaveInfo::instance().getVerificationPropertyWithId(mFlow->id()))
    flow->removeNode(info.getid());
}

void VerificationCanvas::requestCreateTransition(TransitionSaveInfo info)
{
  LOG_DEBUG("VerificationCanvas::requestCreateTransition: {}", info.getid());
  // The model must know the ID before it is inserted.
  if (info.getid().isEmpty())
    info.setId(QUuid::createUuid().toString());

  auto storage = std::make_shared<TransitionSaveInfo>(info);
  SaveInfo::instance().addTransitionToVerificationProperty(mFlow->id(), storage);
}

void VerificationCanvas::requestRemoveTransition(TransitionSaveInfo info)
{
  if (auto flow = SaveInfo::instance().getVerificationPropertyWithId(mFlow->id()))
    flow->removeTransition(info.getid());
}

void VerificationCanvas::onNodeHovered(NodeItem* node, bool entered)
{
  // if (!node)
  //   return;
  //
  // if (entered)
  // {
  //   if (!node || node->hasControl())
  //     return;
  //
  //   auto* control = maki::PipelineDataWidget::create(node->id(), mFlow->config(), parentView());
  //   connect(control, &maki::ControlWidget::activated, this, [this, control] { emit controlCreated(control); });
  //   connect(control, &maki::ControlWidget::dismissed, this, [this, control] { emit controlDismissed(control); });
  //
  //   node->showControls(control, ControlProperties{
  //                                 .fadingMode = ControlProperties::FadingMode::NoFadeOnHover,
  //                                 .position = Config::ControlPosition::Top,
  //                               });
  // }
  // else
  // {
  //   node->hideControlOfType<maki::PipelineDataWidget>();
  // }
}
