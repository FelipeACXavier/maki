#pragma once

#include <functional>

#include <yasmin/blackboard.hpp>

#include "koda_yasmin/lifecycle_types.h"

namespace koda::yasmin_runtime
{
// Implemented by a generated capability wrapper, not by the orchestrator.
// A wrapper may use ROS actions, services, topics, or custom C++ internally.
// Calls to trigger(), abort(), reset() must be concurrency-safe with a ROS
// completion callback; they must never invoke the adapter recursively.
class IOperation
{
public:
  using CompletionCallback = std::function<void(CompletionNotification)>;

  virtual ~IOperation() = default;
  virtual OperationKind kind() const noexcept = 0;

  // This method returns the immediate KODA reply. For Accepted, invoke
  // completion() exactly once later, possibly on a ROS executor thread.
  // For Done/Terminate/Failure, no completion must be reported.
  // The result slots of synchronous services may be set before returning Done.
  virtual TriggerReply trigger(yasmin::Blackboard::SharedPtr blackboard, CompletionCallback completion) = 0;

  // A primitive asynchronous capability may reply only Success/Failure.
  // Handling is reserved for composites. Success guarantees the addressed
  // operation is Idle; Failure leaves it Error.
  virtual AbortReply abort() = 0;

  // Called only for a failed operation (or a no-op on an already Idle state).
  virtual ResetReply reset() = 0;
};
}  // namespace koda::yasmin_runtime
