#pragma once

#include <memory>
#include <optional>
#include <string>

#include <yasmin/state.hpp>

#include "koda_yasmin/operation.h"

namespace koda::yasmin_runtime
{
// Adapts the KODA invocation protocol to a blocking YASMIN State::execute().
// A generated KODA composite calls abort()/reset() to preserve their KODA
// return values; YASMIN's cancel_state() has no way to return those replies.
//
// Each instance is single-flight: execute must not be invoked concurrently.
// Reuse after failure requires reset(). Reuse after a terminal success or
// abort is allowed; callbacks are generation-gated.
class LifecycleState final : public yasmin::State
{
public:
  explicit LifecycleState(std::shared_ptr<IOperation> operation);
  ~LifecycleState() override;

  LifecycleState(const LifecycleState&) = delete;
  LifecycleState& operator=(const LifecycleState&) = delete;

  RunResult executeKoda(yasmin::Blackboard::SharedPtr blackboard);
  std::string execute(yasmin::Blackboard::SharedPtr blackboard) override;

  AbortReply abort();
  ResetReply reset();
  void cancel_state() override;

  Phase phase() const;
  std::uint64_t generation() const;
  std::optional<RunResult> lastRun() const;
  std::optional<AbortReply> lastAbort() const;
  std::string lastError() const;

private:
  struct Shared;
  std::shared_ptr<IOperation> mOperation;
  std::shared_ptr<Shared> mShared;
};
}  // namespace koda::yasmin_runtime
