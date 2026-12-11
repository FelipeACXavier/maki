#pragma once

#include <memory>
#include <vector>

#include "koda_yasmin/data_binding.h"
#include "koda_yasmin/operation.h"

namespace koda::yasmin_runtime
{
// One instance per call site. The capability operation sees a private invocation
// blackboard; generated typed bindings transfer values from/to the caller.
// Output writes are committed only by LifecycleState for a winning success.
class BoundOperation final : public IOperation
{
public:
  BoundOperation(std::shared_ptr<IOperation> inner, std::vector<DataBinding> inputs = {},
                 std::vector<DataBinding> outputs = {});

  OperationKind kind() const noexcept override;
  TriggerReply trigger(BlackboardPtr caller, CompletionCallback completion) override;
  AbortReply abort() override;
  ResetReply reset() override;

private:
  std::shared_ptr<IOperation> mInner;
  std::vector<DataBinding> mInputs;
  std::vector<DataBinding> mOutputs;
};

// A type-agnostic copy in YASMIN >= 6.0; preserves ROS/record value types.
DataBinding copySlot(std::string sourceKey, std::string destinationKey);
}  // namespace koda::yasmin_runtime
