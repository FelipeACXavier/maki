#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>

namespace koda::yasmin_runtime
{
// These are KODA protocol values, not YASMIN state outcomes. In particular,
// a trigger reply of Accepted is NOT a successful terminal outcome.
enum class OperationKind { AsyncAction, SyncService, Composite };
enum class Phase { Idle, Starting, Running, Handling, Error };
enum class TriggerReply { Done, Accepted, Failure, Terminate };
enum class Completion { Success, Failure, Terminated, Aborted };
enum class AbortReply { Success, Failure, Handling };
enum class ResetReply { Success, Failure };
enum class Terminal { Next, Terminate, Fail, Aborted };

// The completion producer must NOT update its result slots directly. Instead,
// place the result writes in commit(), which is called only for the winning
// SUCCESS notification of the current invocation. This prevents a stale ROS
// callback from corrupting a subsequently started invocation's blackboard.
struct CompletionNotification
{
  CompletionNotification(Completion kind, std::function<void()> commit = {},
                         std::optional<std::chrono::steady_clock::time_point> occurredAt = std::nullopt)
    : kind(kind), commit(std::move(commit)), occurredAt(occurredAt) {}

  Completion kind;
  std::function<void()> commit;
  // Optional event-occurrence time supplied by the capability wrapper.
  // When missing, the adapter records the callback arrival time.
  std::optional<std::chrono::steady_clock::time_point> occurredAt;
};

struct RunResult
{
  std::uint64_t generation = 0;
  TriggerReply trigger = TriggerReply::Failure;
  Terminal terminal = Terminal::Fail;
  // Empty for synchronous trigger replies and for abort() that directly
  // transitions the operation to Idle/Error; never fabricate a callback event.
  std::optional<Completion> completion;
  std::optional<std::chrono::steady_clock::time_point> completedAt;
};

namespace outcomes
{
inline constexpr char Next[] = "next";
inline constexpr char Terminated[] = "terminated";
inline constexpr char Failure[] = "failure";
inline constexpr char Aborted[] = "aborted";
}  // namespace outcomes
}  // namespace koda::yasmin_runtime
