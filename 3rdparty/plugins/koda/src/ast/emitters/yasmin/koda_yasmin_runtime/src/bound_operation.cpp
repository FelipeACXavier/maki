#include "koda_yasmin/bound_operation.h"

#include <stdexcept>
#include <utility>

namespace koda::yasmin_runtime
{
BoundOperation::BoundOperation(std::shared_ptr<IOperation> inner, std::vector<DataBinding> inputs,
                               std::vector<DataBinding> outputs)
  : mInner(std::move(inner)), mInputs(std::move(inputs)), mOutputs(std::move(outputs))
{
  if (!mInner)
    throw std::invalid_argument("BoundOperation requires a capability implementation");
}

OperationKind BoundOperation::kind() const noexcept
{
  return mInner->kind();
}

TriggerReply BoundOperation::trigger(BlackboardPtr caller, CompletionCallback completion)
{
  if (!caller)
    throw std::invalid_argument("BoundOperation requires caller blackboard");

  // Each invocation is isolated from other concurrent capability invocations.
  auto local = std::make_shared<yasmin::Blackboard>();
  for (const auto& binding : mInputs)
    binding(caller, local);

  // The original capability must use the callback's commit closure for any
  // asynchronous output writes. Do not copy data out of the local blackboard
  // on an unsuccessful / stale completion.
  auto reply = mInner->trigger(local, [local, caller, outputs = mOutputs, completion = std::move(completion)]
                                    (CompletionNotification notification) mutable {
    if (notification.kind == Completion::Success)
    {
      auto innerCommit = std::move(notification.commit);
      notification.commit = [local, caller, outputs, innerCommit = std::move(innerCommit)]() mutable {
        if (innerCommit)
          innerCommit();
        for (const auto& copy : outputs)
          copy(local, caller);
      };
    }
    completion(std::move(notification));
  });

  // Synchronous service writes are available before trigger() returns DONE.
  if (reply == TriggerReply::Done)
    for (const auto& binding : mOutputs)
      binding(local, caller);

  return reply;
}

AbortReply BoundOperation::abort()
{
  return mInner->abort();
}

ResetReply BoundOperation::reset()
{
  return mInner->reset();
}

DataBinding copySlot(std::string sourceKey, std::string destinationKey)
{
  return [sourceKey = std::move(sourceKey), destinationKey = std::move(destinationKey)]
         (const BlackboardPtr& source, const BlackboardPtr& destination) {
    destination->copy_value_from(*source, sourceKey, destinationKey);
  };
}
}  // namespace koda::yasmin_runtime
