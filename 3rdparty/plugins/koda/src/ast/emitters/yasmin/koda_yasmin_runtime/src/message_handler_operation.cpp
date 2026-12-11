#include "koda_yasmin/message_handler_operation.h"

#include <chrono>
#include <stdexcept>
#include <utility>

namespace koda::yasmin_runtime
{
struct MessageHandlerOperation::Shared
{
  std::mutex mutex;
  std::condition_variable changed;
  bool running = false;
  std::uint64_t generation = 0;
  bool error = false;
  bool abortRequested = false;
  bool accepting = false;
  bool handlerActive = false;
  bool primaryDone = false;
  bool handlerDone = false;
  std::optional<MessageEvent> pending;
  Terminal primaryResult = Terminal::Fail;
  Terminal handlerResult = Terminal::Fail;
};

MessageHandlerOperation::MessageHandlerOperation(std::shared_ptr<IOperation> primary,
                                                 std::shared_ptr<IOperation> handler,
                                                 std::shared_ptr<MessageEventBus> events,
                                                 EventKey key, MessageMode mode,
                                                 std::vector<DataBinding> eventBindings)
  : mEvents(std::move(events)), mKey(key), mMode(mode),
    mEventBindings(std::move(eventBindings)), mShared(std::make_shared<Shared>())
{
  if (!primary || !handler || !mEvents)
    throw std::invalid_argument("MessageHandlerOperation requires primary, handler and event bus");
  mPrimary = std::make_shared<LifecycleState>(std::move(primary));
  mHandler = std::make_shared<LifecycleState>(std::move(handler));
}

MessageHandlerOperation::~MessageHandlerOperation()
{
  (void)abort();
  if (mWorker.joinable() && mWorker.get_id() != std::this_thread::get_id())
    mWorker.join();
  mSubscription.reset();
}

TriggerReply MessageHandlerOperation::trigger(BlackboardPtr bb, CompletionCallback completion)
{
  if (!bb || !completion) return TriggerReply::Failure;
  auto shared = mShared;
  {
    std::lock_guard lock(shared->mutex);
    if (shared->running || shared->error) return TriggerReply::Failure;
  }
  if (mWorker.joinable()) mWorker.join();
  mSubscription.reset();
  std::uint64_t generation;
  {
    std::lock_guard lock(shared->mutex);
    generation = ++shared->generation;
    shared->running = true;
    shared->abortRequested = false;
    shared->accepting = true;
    shared->handlerActive = false;
    shared->primaryDone = false;
    shared->handlerDone = false;
    shared->pending.reset();
  }
  std::weak_ptr<Shared> weak = shared;
  try
  {
    // Register before launching primary: events emitted synchronously in its
    // trigger() must not be lost.
    mSubscription = mEvents->subscribe(mKey, [weak, generation](const MessageEvent& event) {
      if (auto state = weak.lock())
      {
        std::lock_guard lock(state->mutex);
        if (state->generation != generation || !state->running || state->abortRequested || !state->accepting ||
            state->handlerActive || state->pending || state->primaryDone)
          return;
        state->pending = event;
        state->changed.notify_all();
      }
    });
    mWorker = std::thread([this, bb = std::move(bb), completion = std::move(completion), shared]() mutable {
      execute(std::move(bb), std::move(completion), shared);
    });
  }
  catch (...)
  {
    mSubscription.reset();
    std::lock_guard lock(shared->mutex);
    shared->running = false;
    shared->error = true;
    return TriggerReply::Failure;
  }
  return TriggerReply::Accepted;
}

BlackboardPtr MessageHandlerOperation::handlerBlackboard(const BlackboardPtr& bb,
                                                          const MessageEvent& event) const
{
  auto local = std::make_shared<yasmin::Blackboard>();
  for (const auto& key : bb->keys()) local->copy_value_from(*bb, key, key);
  if (event.payload)
  {
    for (const auto& key : event.payload->keys())
      local->copy_value_from(*event.payload, key, key);
    for (const auto& binding : mEventBindings)
      binding(event.payload, local);
  }
  else if (!mEventBindings.empty())
    throw std::invalid_argument("KODA signal is missing its declared event arguments");
  return local;
}

Completion MessageHandlerOperation::asNotification(Terminal result)
{
  switch (result)
  {
    case Terminal::Next: return Completion::Success;
    case Terminal::Terminate: return Completion::Terminated;
    case Terminal::Aborted: return Completion::Aborted;
    case Terminal::Fail: return Completion::Failure;
  }
  return Completion::Failure;
}

void MessageHandlerOperation::execute(BlackboardPtr bb, CompletionCallback completion,
                                       std::shared_ptr<Shared> shared)
{
  std::thread primaryThread;
  std::thread handlerThread;
  Terminal result = Terminal::Fail;
  bool handlerStarted = false;
  bool forceStop = false;

  auto stopChild = [](const std::shared_ptr<LifecycleState>& state) {
    const auto phase = state->phase();
    if (phase == Phase::Error) return false;
    if (phase == Phase::Running || phase == Phase::Starting || phase == Phase::Handling)
      return state->abort() != AbortReply::Failure;
    return true;
  };

  try
  {
    primaryThread = std::thread([this, bb, shared] {
      Terminal outcome = Terminal::Fail;
      try { outcome = mPrimary->executeKoda(bb).terminal; } catch (...) {}
      std::lock_guard lock(shared->mutex);
      shared->primaryResult = outcome;
      shared->primaryDone = true;
      shared->accepting = false;
      shared->changed.notify_all();
    });

    while (true)
    {
      std::optional<MessageEvent> event;
      bool abortRequested = false;
      bool primaryDone = false;
      bool handlerDone = false;
      Terminal primaryResult = Terminal::Fail;
      Terminal handlerResult = Terminal::Fail;
      {
        std::unique_lock lock(shared->mutex);
        shared->changed.wait(lock, [&] {
          return shared->abortRequested || shared->pending || shared->primaryDone ||
                 (shared->handlerActive && shared->handlerDone);
        });
        abortRequested = shared->abortRequested;
        primaryDone = shared->primaryDone;
        primaryResult = shared->primaryResult;
        handlerDone = shared->handlerDone;
        handlerResult = shared->handlerResult;
        if (shared->pending && !abortRequested && !primaryDone && !shared->handlerActive)
        {
          event = std::move(shared->pending);
          shared->pending.reset();
          shared->handlerActive = true;
          shared->handlerDone = false;
          if (mMode == MessageMode::Interrupting) shared->accepting = false;
        }
        // If primary already completed, the pending event is not eligible.
        if (primaryDone) shared->pending.reset();
      }

      if (abortRequested)
      {
        bool ok = stopChild(mPrimary);
        if (handlerStarted) ok = stopChild(mHandler) && ok;
        result = ok ? Terminal::Aborted : Terminal::Fail;
        forceStop = true;
        break;
      }

      if (event)
      {
        if (mMode == MessageMode::Interrupting)
        {
          if (!stopChild(mPrimary))
          {
            result = Terminal::Fail;
            forceStop = true;
            break;
          }
          if (primaryThread.joinable()) primaryThread.join();
          // Abort may run a nested handler; never start the signal handler
          // until that operation finishes its cleanup.
          if (mPrimary->phase() == Phase::Error)
          {
            result = Terminal::Fail;
            break;
          }
        }
        auto handlerBb = handlerBlackboard(bb, *event);
        handlerStarted = true;
        handlerThread = std::thread([this, handlerBb, shared] {
          Terminal outcome = Terminal::Fail;
          try { outcome = mHandler->executeKoda(handlerBb).terminal; } catch (...) {}
          std::lock_guard lock(shared->mutex);
          shared->handlerResult = outcome;
          shared->handlerDone = true;
          shared->changed.notify_all();
        });
        continue;
      }

      if (handlerStarted && handlerDone)
      {
        if (handlerThread.joinable()) handlerThread.join();
        handlerStarted = false;
        if (mMode == MessageMode::Interrupting)
        {
          result = handlerResult;
          break;
        }
        if (handlerResult != Terminal::Next)
        {
          const bool ok = stopChild(mPrimary);
          result = ok ? handlerResult : Terminal::Fail;
          forceStop = true;
          break;
        }
        {
          std::lock_guard lock(shared->mutex);
          shared->handlerActive = false;
          shared->handlerDone = false;
          // A completed primary ends the subscription, even if an event
          // arrived immediately after the handler's completion.
          if (shared->primaryDone)
          {
            result = shared->primaryResult;
            break;
          }
        }
        continue;
      }
      if (primaryDone)
      {
        if (handlerStarted) // non-interrupting handler must finish too
        {
          // Avoid a spin while waiting for the handler result.
          std::unique_lock lock(shared->mutex);
          shared->changed.wait(lock, [&] { return shared->abortRequested || shared->handlerDone; });
          continue;
        }
        result = primaryResult;
        break;
      }
    }
  }
  catch (...) { result = Terminal::Fail; forceStop = true; }

  // Cleanup happens before making the terminal result visible to parents.
  {
    std::lock_guard lock(shared->mutex);
    shared->accepting = false;
    shared->pending.reset();
  }
  mSubscription.reset();
  if (forceStop)
  {
    if (!stopChild(mPrimary)) result = Terminal::Fail;
    if (handlerStarted && !stopChild(mHandler)) result = Terminal::Fail;
  }
  if (primaryThread.joinable()) primaryThread.join();
  if (handlerThread.joinable()) handlerThread.join();
  {
    std::lock_guard lock(shared->mutex);
    if (shared->abortRequested && result != Terminal::Fail) result = Terminal::Aborted;
    shared->error = result == Terminal::Fail;
    shared->running = false;
    shared->handlerActive = false;
    shared->changed.notify_all();
  }
  completion(CompletionNotification{asNotification(result)});
}

AbortReply MessageHandlerOperation::abort()
{
  auto shared = mShared;
  {
    std::lock_guard lock(shared->mutex);
    if (!shared->running) return shared->error ? AbortReply::Failure : AbortReply::Success;
    shared->abortRequested = true;
    shared->accepting = false;
    shared->pending.reset();
    shared->changed.notify_all();
  }
  // The composite may still own a running handler or primary. Returning
  // HANDLING accurately reports the deferred cleanup obligation.
  return AbortReply::Handling;
}

ResetReply MessageHandlerOperation::reset()
{
  {
    std::lock_guard lock(mShared->mutex);
    if (mShared->running) return ResetReply::Failure;
  }
  if (mWorker.joinable()) mWorker.join();
  for (const auto& child : {mPrimary, mHandler})
    if (child->phase() == Phase::Error && child->reset() != ResetReply::Success)
      return ResetReply::Failure;
  std::lock_guard lock(mShared->mutex);
  mShared->error = false;
  mShared->abortRequested = false;
  return ResetReply::Success;
}
} // namespace koda::yasmin_runtime
