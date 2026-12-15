#include "node_factory.h"

// General
#include "document/node_info.h"
#include "keys.h"
#include "logging.h"

// Structure
#include "canvas/structure/capability_node.h"
#include "canvas/structure/task_node.h"

// Behaviour
#include "canvas/behaviour/capability_call_node.h"
#include "canvas/behaviour/continue_node.h"
#include "canvas/behaviour/failure_node.h"
#include "canvas/behaviour/flow_abort_node.h"
#include "canvas/behaviour/flow_call_node.h"
#include "canvas/behaviour/join_node.h"
#include "canvas/behaviour/link_in_node.h"
#include "canvas/behaviour/link_out_node.h"
#include "canvas/behaviour/repeat_node.h"
#include "canvas/behaviour/start_node.h"
#include "canvas/behaviour/success_node.h"
#include "canvas/behaviour/terminate_node.h"
#include "canvas/behaviour/within_node.h"
#include "canvas/pipeline/pipeline_node.h"

// Verification nodes
#include "canvas/verification/aborted_node.h"
#include "canvas/verification/always_node.h"
#include "canvas/verification/and_node.h"
#include "canvas/verification/between_node.h"
#include "canvas/verification/eventually_node.h"
#include "canvas/verification/failed_node.h"
#include "canvas/verification/if_node.h"
#include "canvas/verification/immediately_node.h"
#include "canvas/verification/implies_node.h"
#include "canvas/verification/never_node.h"
#include "canvas/verification/not_node.h"
#include "canvas/verification/or_node.h"
#include "canvas/verification/rejected_node.h"
#include "canvas/verification/result_node.h"
#include "canvas/verification/running_node.h"
#include "canvas/verification/started_node.h"
#include "canvas/verification/stopped_node.h"
#include "canvas/verification/succeeded_node.h"
#include "canvas/verification/unless_node.h"
#include "canvas/verification/until_node.h"

NodeItem* NodeFactory::create(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition, std::shared_ptr<NodeConfig> nodeConfig,
                              Types::LibraryTypes canvasType, QGraphicsItem* parent)
{
  if (!info)
    return nullptr;

  LOG_DEBUG("Creating: {}", info->getnodeId());
  if (canvasType == Types::LibraryTypes::PIPELINE)
    return new PipelineNode(id, info, initialPosition, nodeConfig, parent);

  if (info->getnodeId() == ConfigKeys::CAPABILITY_CALL_NODE)
    return new CapabilityCallNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::FLOW_CALL_NODE)
    return new FlowCallNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::FLOW_ABORT_NODE)
    return new FlowAbortNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::WITHIN_NODE)
    return new WithinNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::REPEAT_NODE)
    return new RepeatNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::JOIN_NODE)
    return new JoinNode(id, info, initialPosition, nodeConfig, parent);
  // Link nodes
  else if (info->getnodeId() == ConfigKeys::LINK_IN_NODE)
    return new LinkInNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::LINK_OUT_NODE)
    return new LinkOutNode(id, info, initialPosition, nodeConfig, parent);
  // Header only nodes
  else if (info->getnodeId() == ConfigKeys::CONTINUE_NODE)
    return new ContinueNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::START_NODE)
    return new StartNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::SUCCESS_NODE)
    return new SuccessNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::TERMINATE_NODE)
    return new TerminateNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::FAILURE_NODE)
    return new FailureNode(id, info, initialPosition, nodeConfig, parent);
  // Failure
  else if (info->getnodeId() == ConfigKeys::AND_VERIFICATION_NODE)
    return new AndNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::OR_VERIFICATION_NODE)
    return new OrNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::IMPLIES_VERIFICATION_NODE)
    return new ImpliesNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::UNTIL_VERIFICATION_NODE)
    return new UntilNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::UNLESS_VERIFICATION_NODE)
    return new UnlessNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::NOT_VERIFICATION_NODE)
    return new NotNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::EVENTUALLY_VERIFICATION_NODE)
    return new EventuallyNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::IMMEDIATELY_VERIFICATION_NODE)
    return new ImmediatelyNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::IF_VERIFICATION_NODE)
    return new IfNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::BETWEEN_VERIFICATION_NODE)
    return new BetweenNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::STARTED_VERIFICATION_NODE)
    return new StartedNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::STOPPED_VERIFICATION_NODE)
    return new StoppedNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::RUNNING_VERIFICATION_NODE)
    return new RunningNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::REJECTED_VERIFICATION_NODE)
    return new RejectedNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::ABORTED_VERIFICATION_NODE)
    return new AbortedNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::SUCCEEDED_VERIFICATION_NODE)
    return new SucceededNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::FAILED_VERIFICATION_NODE)
    return new FailedNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::ALWAYS_VERIFICATION_NODE)
    return new AlwaysNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::NEVER_VERIFICATION_NODE)
    return new NeverNode(id, info, initialPosition, nodeConfig, parent);
  else if (info->getnodeId() == ConfigKeys::RESULT_VERIFICATION_NODE)
    return new ResultNode(id, info, initialPosition, nodeConfig, parent);

  // Structure
  else if (info->getnodeId() == ConfigKeys::TASK_NODE)
    return new TaskNode(id, info, initialPosition, nodeConfig, parent);
  else
    return new CapabilityNode(id, info, initialPosition, nodeConfig, parent);

  return nullptr;
}
