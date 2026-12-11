#pragma once

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "koda_yasmin/lifecycle_state.h"
#include "koda_yasmin/message_event_bus.h"

namespace koda::yasmin_runtime
{
enum class MessageMode { Interrupting, ContinuePrimary };

// on message(H): interrupt the primary, then run H.
// on message(H --> continue): keep primary running while H executes;
// repeated messages during an active handler are ignored. When an active
// handler exists, ordinary success requires both primary and handler success.
// Any IOperation can be used as the primary or handler.
class MessageHandlerOperation final : public IOperation
{
public:
  MessageHandlerOperation(std::shared_ptr<IOperation> primary,
                          std::shared_ptr<IOperation> handler,
                          std::shared_ptr<MessageEventBus> events,
                          EventKey key, MessageMode mode,
                          std::vector<DataBinding> eventBindings = {});
  ~MessageHandlerOperation() override;
  MessageHandlerOperation(const MessageHandlerOperation&) = delete;
  MessageHandlerOperation& operator=(const MessageHandlerOperation&) = delete;

  OperationKind kind() const noexcept override { return OperationKind::Composite; }
  TriggerReply trigger(BlackboardPtr bb, CompletionCallback completion) override;
  AbortReply abort() override;
  ResetReply reset() override;

private:
  struct Shared;
  void execute(BlackboardPtr bb, CompletionCallback completion,
               std::shared_ptr<Shared> shared);
  BlackboardPtr handlerBlackboard(const BlackboardPtr& bb, const MessageEvent& event) const;
  static Completion asNotification(Terminal result);

  std::shared_ptr<LifecycleState> mPrimary;
  std::shared_ptr<LifecycleState> mHandler;
  std::shared_ptr<MessageEventBus> mEvents;
  EventKey mKey;
  MessageMode mMode;
  std::vector<DataBinding> mEventBindings;
  std::shared_ptr<Shared> mShared;
  MessageEventBus::Subscription mSubscription;
  std::thread mWorker;
};
} // namespace koda::yasmin_runtime
