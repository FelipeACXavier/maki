#include "dezyne_ros_emitter.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <sstream>

#include "logging.h"

namespace koda::dezyne
{

VoidResult RosEmitter::write(const ir::Program& program, const Model& model, const SymbolRegistry& symbols, const koda::types::TypeRegistry& registry,
                             const RosEmitterOptions& options)
{
  mProgram = &program;
  mModel = &model;
  mSymbols = &symbols;
  mOptions = options;

  mTypeRegistry = registry;
  mRosMapper = std::make_shared<koda::ros::RosDatatypeMapper>(registry);

  mCapabilities.clear();
  mTasks.clear();
  mDependencies.clear();
  mPackageDeps.clear();
  mCmakeDeps.clear();
  mGeneratedFiles.clear();

  mDependencies.insert("rclcpp");
  mDependencies.insert("rclcpp_action");
  mDependencies.insert("tf2_ros");

  RETURN_ON_FAILURE(collect());

  if (mOptions.outputDir.empty())
    return VoidResult::Failed("ROS emitter output directory is empty");

  std::filesystem::create_directories(mOptions.outputDir / "include");
  std::filesystem::create_directories(mOptions.outputDir / "src");
  std::filesystem::create_directories(mOptions.outputDir / "launch");
  std::filesystem::create_directories(mOptions.outputDir / "config");

  emitSupportFiles();
  emitSupervisor();
  emitGlueClasses();

  for (const auto& c : mModel->mComponents)
    for (const auto& i : c.instances)
      if (i.typeName == "calarm")
      {
        (void)writeFile(mOptions.outputDir / "include" / "calarm.hh", emitAlarmHeader());
        (void)writeFile(mOptions.outputDir / "src" / "calarm.cc", emitAlarmSource());
        return VoidResult();
      }

  return VoidResult();
}

VoidResult RosEmitter::collect()
{
  for (const auto& component : mProgram->components)
    if (component.kind == ir::ComponentKind::Task)
      collectTask(component);
    else if (component.kind == ir::ComponentKind::Capability)
      RETURN_ON_FAILURE(collectCapability(component));

  return VoidResult();
}

void RosEmitter::collectTask(const ir::Component& component)
{
  Task task;
  task.name = lower(component.name) + "_task";
  task.cppName = cppName(component.name);
  task.className = "c" + lower(component.name);
  mTasks.push_back(std::move(task));
}

VoidResult RosEmitter::collectCapability(const ir::Component& component)
{
  Capability cap;
  cap.component = &component;
  cap.sourceName = component.name;
  cap.name = lower(identifier(component.name));
  cap.cppName = cppName(component.name);
  cap.className = "c" + cap.name;

  // These fields are based on the IR extension agreed in the conversation.
  // If metadata is an unordered_map instead of std::map this code is unchanged.
  if (const auto it = component.metadata.find("route"); it != component.metadata.end())
    cap.route = it->second;

  if (const auto it = component.metadata.find("message"); it != component.metadata.end())
    cap.message = it->second;

  if (const auto it = component.metadata.find("call_kind"); it != component.metadata.end() && it->second == "action")
    cap.supervisorIncludes.push_back("#include <rclcpp_action/rclcpp_action.hpp>");

  const auto instances = mSymbols->instancesOf(component.symbol);
  if (instances.size() > 1)
    return VoidResult::Failed("Multiple capabilities of the same type");

  if (!instances.empty())
    cap.calls = mModel->callSitesForReceiver(instances.front());

  std::sort(cap.calls.begin(), cap.calls.end(), [](const CallSite* lhs, const CallSite* rhs) {
    if (lhs->target != rhs->target)
      return lhs->target < rhs->target;

    return lhs->targetOrdinal < rhs->targetOrdinal;
  });

  LOG_DEBUG("Capability {} has {} actions", cap.name, component.actions.size());
  for (const auto& action : component.actions)
  {
    Action rosAction;
    for (const auto& event : action.events)
    {
      LOG_DEBUG("Collecting event {} (type: {}) of {}", event.name, (int)event.kind, cap.name);
      switch (event.kind)
      {
        case ir::EventKind::Trigger:
        case ir::EventKind::In:
        {
          auto callSite = std::find_if(cap.calls.begin(), cap.calls.end(), [event](const CallSite* site) { return site && site->target == event.symbol; });
          if (callSite != cap.calls.end())
            rosAction.trigger = &event;

          break;
        }
        case ir::EventKind::Return:
        case ir::EventKind::Out:
        {
          rosAction.onReturn = &event;
          break;
        }
        case ir::EventKind::Error:
        {
          rosAction.onError = &event;
          break;
        }
        case ir::EventKind::Abort:
        {
          rosAction.onAbort = &event;
          break;
        }
      }
    }

    if (rosAction.trigger)
      cap.actions.push_back(rosAction);
  }

  // Temporary hard-coded capability emitter registry.
  // This is intentionally the future plugin seam.
  const auto normalized = lower(identifier(component.name));

  LOG_DEBUG("Done collecting capability {} ('{}') with {} actions", cap.name, normalized, cap.actions.size());
  if (normalized == "drive")
    collectDrive(cap);
  else if (normalized == "arucodetection")
    collectObjectDetection(cap);
  else if (normalized == "grip")
    collectGrip(cap);
  else if (normalized == "approach")
    collectApproach(cap);
  else if (normalized == "batterymonitoring")
    collectBatteryMonitor(cap);
  else if (normalized == "gasdetector")
    RETURN_ON_FAILURE(collectGasDetector(cap));
  else if (normalized == "siren")
    collectSiren(cap);
  // Keep the capability anyway: the Dezyne adapter can still be generated,
  // even though the Supervisor method bodies will have to be provided later.
  else
    LOG_WARNING("No capability-specific ROS generator for '{}'", component.name);

  if (cap.actions.empty())
    LOG_DEBUG("Capability {} has no actions", cap.name);

  mCapabilities.push_back(std::move(cap));

  return VoidResult();
}

const ir::Event* RosEmitter::findEvent(const ir::Component& component, SymbolId symbol) const
{
  for (const auto& action : component.actions)
    for (const auto& event : action.events)
      if (event.symbol == symbol)
        return &event;

  return nullptr;
}

const CallSite* RosEmitter::callForPort(const Capability& capability, const std::string& port) const
{
  const auto it = std::find_if(capability.calls.begin(), capability.calls.end(), [&port](const CallSite* call) { return call && call->targetPort == port; });
  return it == capability.calls.end() ? nullptr : *it;
}

std::vector<RosEmitter::PortBinding> RosEmitter::actionPorts(const Capability& capability) const
{
  std::vector<PortBinding> result;
  if (!capability.component)
  {
    LOG_DEBUG("No component for capability: {}", capability.className);
    return result;
  }

  // The Dezyne component itself is authoritative for the ports that the
  // generated skeleton will require us to implement.
  const auto cName = "c" + lower(identifier(capability.component->name));
  const auto* dznComponent = mModel->findComponent(cName);
  if (!dznComponent)
  {
    LOG_DEBUG("No dezyne component: {}", cName);
    return result;
  }

  for (const auto& port : dznComponent->ports)
  {
    if (port.protocol != PortProtocol::External)
      continue;

    const auto* symbol = mModel->mSymbols.get(port.symbol);
    if (!symbol)
      continue;

    const ir::Event* event = nullptr;
    if (symbol->origin.sourceSymbol)
      event = findEvent(*capability.component, *symbol->origin.sourceSymbol);

    result.push_back({
      .port = symbol->name,
      .event = event,
      .call = callForPort(capability, symbol->name),
    });
  }

  return result;
}

void RosEmitter::emitSupportFiles()
{
  (void)writeFile(mOptions.outputDir / "CMakeLists.txt", emitCMakeLists());
  (void)writeFile(mOptions.outputDir / "package.xml", emitPackageXml());
  (void)writeFile(mOptions.outputDir / "include" / "blackboard.hh", emitBlackboardHeader());
  (void)writeFile(mOptions.outputDir / "src" / "main.cpp", emitMainCpp());
  (void)writeFile(mOptions.outputDir / "launch" / mOptions.launchFile, emitLaunchPy());

  (void)writeFile(mOptions.outputDir / "include" / "maki_reporter.hh", emitReporterHeader());
  (void)writeFile(mOptions.outputDir / "src" / "maki_reporter.cc", emitReporterSource());

  if (!mOptions.singleLaunch)
    (void)writeFile(mOptions.outputDir / "launch" / ("extra-" + mOptions.launchFile), emitExtraLaunchPy());

  (void)writeFile(mOptions.outputDir / "config" / "params.yaml", emitParamsYaml());
}

void RosEmitter::emitSupervisor()
{
  (void)writeFile(mOptions.outputDir / "include" / "supervisor.hh", emitSupervisorHeader());
  (void)writeFile(mOptions.outputDir / "src" / "supervisor.cc", emitSupervisorSource());
}

void RosEmitter::emitGlueClasses()
{
  for (const auto& cap : mCapabilities)
  {
    if (cap.actions.empty())
      continue;

    LOG_DEBUG("Emitting glue for {}", cap.className);
    (void)writeFile(mOptions.outputDir / "include" / (cap.className + ".hh"), emitGlueHeader(cap));
    (void)writeFile(mOptions.outputDir / "src" / (cap.className + ".cc"), emitGlueSource(cap));
  }
}

std::string RosEmitter::emitBlackboardHeader() const
{
  return R"(#pragma once

#include <any>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

class Blackboard
{
public:
  template <typename T>
  void set(const std::string& slot, T value)
  {
    std::scoped_lock lock(mMutex);
    mValues[slot] = std::move(value);
  }

  template <typename T>
  T get(const std::string& slot) const
  {
    std::scoped_lock lock(mMutex);

    const auto it = mValues.find(slot);
    if (it == mValues.end())
      throw std::runtime_error("Blackboard slot '" + slot + "' does not exist");

    return std::any_cast<T>(it->second);
  }

  bool contains(const std::string& slot) const
  {
    std::scoped_lock lock(mMutex);
    return mValues.find(slot) != mValues.end();
  }

private:
  mutable std::mutex mMutex;
  std::unordered_map<std::string, std::any> mValues;
};
)";
}

std::string RosEmitter::emitAlarmHeader() const
{
  return R"(#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>

#include "alarm.hh"
#include "async_task.hh"

class calarm : public skel::calarm
{
public:
  calarm(dzn::locator const& locator);
  ~calarm();

  void api_set(int millis) override;
  void api_reset() override;

  bool WakeUpIn(std::chrono::microseconds time, std::function<void()> callback);
  void Cancel();
  bool IsCancelled() const;
  std::chrono::time_point<std::chrono::high_resolution_clock> StartTime() const;

  // Note that at any point the active status may change
  bool IsActive() const;

  std::chrono::microseconds GetDuration() const;

private:
  enum class AlarmState
  {
    Inactive,
    Active,
    Canceled
  } mAlarmState;

  mutable std::mutex mAlarmStateMutex;

  AsyncTask mAlarmTask;

  std::chrono::time_point<std::chrono::high_resolution_clock> mStart, mEnd;
  std::chrono::microseconds mDuration;
  std::function<void()> mWakeupCallback;

  std::condition_variable mAlarmCond;
  std::condition_variable mAlarmDone;

  void CancelUnlocked(std::unique_lock<std::mutex>& lck);
  void ExecuteTask();

  void WaitUntilDone(std::unique_lock<std::mutex>& lck);
};
)";
}

std::string RosEmitter::emitAlarmSource() const
{
  return R"(#include "calarm.hh"

#include <chrono>
#include <functional>

calarm::calarm(dzn::locator const& locator)
    : skel::calarm(locator)
    , mAlarmState(AlarmState::Inactive)
    , mAlarmTask(std::bind(&calarm::ExecuteTask, this))
{
}

calarm::~calarm()
{
  Cancel();
}

void calarm::api_set(int millis)
{
  WakeUpIn(std::chrono::milliseconds(millis), [this]() { api_timeout(); });
}

void calarm::api_reset()
{
  Cancel();
}

bool calarm::WakeUpIn(std::chrono::microseconds time, std::function<void()> callback)
{
  if (time < std::chrono::microseconds(0))
  {
    return false;
  }

  std::unique_lock<std::mutex> lck(mAlarmStateMutex);

  CancelUnlocked(lck);

  mWakeupCallback = callback;
  mDuration = time;
  mStart = std::chrono::high_resolution_clock::now();
  mEnd = mStart + mDuration;
  mAlarmState = AlarmState::Active;

  mAlarmTask.Trigger();

  return true;
}

void calarm::Cancel()
{
  std::unique_lock<std::mutex> lck(mAlarmStateMutex);

  CancelUnlocked(lck);
}

void calarm::CancelUnlocked(std::unique_lock<std::mutex>& lck)
{
  if (mAlarmState != AlarmState::Inactive)
  {
    mAlarmState = AlarmState::Canceled;
    mAlarmCond.notify_all();
  }

  WaitUntilDone(lck);
}

bool calarm::IsActive() const
{
  std::unique_lock<std::mutex> lck(mAlarmStateMutex);
  return mAlarmState == AlarmState::Active;
}

bool calarm::IsCancelled() const
{
  std::unique_lock<std::mutex> lck(mAlarmStateMutex);
  return mAlarmState == AlarmState::Canceled;
}

void calarm::WaitUntilDone(std::unique_lock<std::mutex>& lck)
{
  if (mAlarmTask.IsCurrentThread())
    return;

  mAlarmDone.wait(lck, [this] { return mAlarmState == AlarmState::Inactive; });
}

std::chrono::time_point<std::chrono::high_resolution_clock> calarm::StartTime() const
{
  return mStart;
}

std::chrono::microseconds calarm::GetDuration() const
{
  return mDuration;
}

void calarm::ExecuteTask()
{
  bool timeoutOccurred = true;
  {
    std::unique_lock<std::mutex> lck(mAlarmStateMutex);
    timeoutOccurred = !mAlarmCond.wait_until(lck, mEnd, [this] { return !mAlarmTask.IsExecuting() || mAlarmState != AlarmState::Active; });
    mAlarmState = AlarmState::Inactive;
  }

  if (timeoutOccurred)
  {
    if (mWakeupCallback != nullptr)
      mWakeupCallback();
  }

  // {
  //   std::unique_lock<std::mutex> lck(mAlarmStateMutex);
  //   std::cout << "Set inactive" << std::endl;
  //   mAlarmState = AlarmState::Inactive;
  // }

    mAlarmDone.notify_all();
  }
)";
}

std::string RosEmitter::emitSupervisorHeader() const
{
  std::ostringstream ss;

  ss << "#pragma once\n\n";
  ss << "#include <functional>\n";
  ss << "#include <memory>\n";
  ss << "#include <mutex>\n";
  ss << "#include <thread>\n";
  ss << "#include <rclcpp/rclcpp.hpp>\n";
  ss << "#include <tf2_ros/buffer.h>\n";
  ss << "#include <tf2_ros/transform_listener.h>\n";
  ss << "#include \"blackboard.hh\"\n";
  ss << "#include \"types.hh\"\n\n";

  for (const auto& cap : mCapabilities)
    for (const auto& include : cap.supervisorIncludes)
      ss << include << "\n";

  ss << "\nclass " << mOptions.supervisorClass << " : public rclcpp::Node\n";
  ss << "{\n";
  ss << "public:\n";
  ss << "  " << mOptions.supervisorClass << "();\n";
  ss << "  void start();\n\n";

  for (const auto& cap : mCapabilities)
  {
    for (const auto& action : cap.actions)
    {
      if (action.trigger)
        ss << "  Result " << cap.name << action.trigger->name << "(" << argDecls(action.trigger->arguments) << ");\n";

      if (action.onAbort)
        ss << "  Result " << cap.name << action.onAbort->name << "(" << argDecls(action.onAbort->arguments) << ");\n";
    }

    if (!cap.component)
      continue;

    for (const auto& param : cap.component->variables)
      ss << std::format("  {} get_{}_{}();\n", cppType(param.type), cap.name, param.name);

    ss << "\n";
  }

  ss << "  std::function<void()> started;\n";

  for (const auto& cap : mCapabilities)
  {
    const auto ports = actionPorts(cap);
    for (const auto& action : cap.actions)
    {
      if (action.onReturn && isTriggerEnabled(action.onReturn, ports))
        ss << "  " << callbackType(*action.onReturn) << " " << cap.name << "_" << action.onReturn->name << ";\n";

      if (action.onError && isTriggerEnabled(action.onError, ports))
        ss << "  " << callbackType(*action.onError) << " " << cap.name << "_" << action.onError->name << ";\n";
    }
  }

  ss << "\nprivate:\n";
  ss << "  std::mutex " << mOptions.abortLock << ";\n";
  ss << "  bool " << mOptions.abortFlag << "{false};\n";
  ss << "  std::unordered_map<std::string, std::thread> " << mOptions.taskThread << ";\n";
  ss << "  rclcpp::TimerBase::SharedPtr timer_;\n";
  ss << "  tf2_ros::Buffer " << mOptions.tfBuffer << ";\n";
  ss << "  tf2_ros::TransformListener tf_listener_;\n";
  ss << "  rclcpp::CallbackGroup::SharedPtr " << mOptions.callbackGroup << ";\n\n";

  for (const auto& cap : mCapabilities)
  {
    for (const auto& member : cap.supervisorMembers)
      ss << "  " << member << "\n";
    ss << "\n";
  }

  ss << "};\n";
  return ss.str();
}

std::string RosEmitter::emitSupervisorSource() const
{
  std::ostringstream ss;

  ss << "#include \"supervisor.hh\"\n\n";
  ss << "using namespace std::chrono_literals;\n\n";

  ss << mOptions.supervisorClass << "::" << mOptions.supervisorClass << "()\n";
  ss << "  : rclcpp::Node(\"supervisor\")\n";
  ss << "  , " << mOptions.tfBuffer << "(this->get_clock())\n";
  ss << "  , tf_listener_(" << mOptions.tfBuffer << ")\n";
  ss << "{\n";
  ss << "  " << mOptions.callbackGroup << " = create_callback_group(rclcpp::CallbackGroupType::Reentrant);\n";
  ss << "  rclcpp::SubscriptionOptions " << mOptions.subscriptionOptions << ";\n";
  ss << "  " << mOptions.subscriptionOptions << ".callback_group = " << mOptions.callbackGroup << ";\n";

  for (const auto& cap : mCapabilities)
  {
    ss << std::format("  // {} =====================================================\n", cap.name);
    for (const auto& parameter : cap.parameters)
      ss << "  " << parameter << "\n";

    for (const auto& param : cap.component->variables)
    {
      const std::string varName = std::format("{}_{}", cap.name, param.name);
      ss << std::format("  {} {} = {};\n", cppType(param.type), varName, emitExpression(param.initial));
      ss << std::format("  declare_parameter<{}>(\"{}.{}\", {});\n", cppType(param.type), cap.name, param.name, varName);
    }

    for (const auto& ctor : cap.supervisorCtor)
      ss << "  " << ctor << "\n";

    ss << "\n";
  }

  ss << "  timer_ = create_wall_timer(2s, std::bind(&" << mOptions.supervisorClass << "::start, this));\n";
  ss << "}\n\n";

  ss << "void " << mOptions.supervisorClass << "::start()\n";
  ss << "{\n";
  ss << "  RCLCPP_INFO(this->get_logger(), \"Starting supervisor\");\n";
  ss << "  timer_->cancel();\n";
  ss << "  {\n";
  ss << "    std::unique_lock<std::mutex> lock(" << mOptions.abortLock << ");\n";
  ss << "    " << mOptions.abortFlag << " = false;\n";
  ss << "  }\n";

  for (const auto& cap : mCapabilities)
    for (const auto& line : cap.supervisorStart)
      ss << "  " << line << "\n";

  ss << "  if (started)\n";
  ss << "    started();\n";
  ss << "}\n\n";

  for (const auto& cap : mCapabilities)
  {
    for (const auto& param : cap.component->variables)
    {
      ss << std::format("{} {}::get_{}_{}()\n", cppType(param.type), mOptions.supervisorClass, cap.name, param.name);
      ss << std::format("{{\n"
                        "  return get_parameter(\"{}.{}\").as_{}();\n"
                        "}}\n",
                        cap.name, param.name, cppType(param.type));
    }

    for (const auto& line : cap.supervisorMethods)
      ss << line << "\n";

    ss << "\n";
  }

  return ss.str();
}

std::string RosEmitter::emitReporterHeader() const
{
  return R"(#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <optional>
#include <string>
#include <string_view>

namespace maki
{
enum class ExecutionState
{
  Started,
  Succeeded,
  Failed,
  Aborted
};

struct ExecutionEvent
{
  char domain[32]{};
  char artifactId[64]{};
  char kind[32]{};
  char id[256]{};

  ExecutionState state = ExecutionState::Started;
};

static_assert(std::is_trivially_copyable_v<ExecutionEvent>);
// static_assert(sizeof(ExecutionEvent) == 385);

class MakiExecutionReporter
{
public:
  explicit MakiExecutionReporter(std::string host = "127.0.0.1", std::uint16_t port = 5555);
  ~MakiExecutionReporter();

  MakiExecutionReporter(const MakiExecutionReporter&) = delete;
  MakiExecutionReporter& operator=(const MakiExecutionReporter&) = delete;

  void report(const ExecutionEvent& event);
  bool ensureConnected();

private:
  enum class ConnectionState
  {
    Disconnected,
    Connecting,
    Connected
  };

  bool connectToServer();
  bool checkConnection();
  bool sendMessage(const ExecutionEvent& event);

  void disconnect();

  std::string mHost;
  std::uint16_t mPort;

  int mSocket = -1;

  ConnectionState mState = ConnectionState::Disconnected;

  std::mutex mMutex;
  std::chrono::steady_clock::time_point mNextConnectionAttempt{};
  static constexpr auto RECONNECT_INTERVAL = std::chrono::seconds(1);
  static constexpr auto CONNECTION_TIMEOUT = std::chrono::seconds(2);
  std::chrono::steady_clock::time_point mConnectionDeadline{};
};
}  // namespace maki
)";
}

std::string RosEmitter::emitReporterSource() const
{
  return R"(
#include "maki_reporter.hh"

#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <utility>

namespace maki
{

MakiExecutionReporter::MakiExecutionReporter(std::string host, std::uint16_t port)
    : mHost(std::move(host))
    , mPort(port)
{
}

MakiExecutionReporter::~MakiExecutionReporter()
{
  disconnect();
}

void MakiExecutionReporter::report(const ExecutionEvent& event)
{
  std::unique_lock<std::mutex> lock(mMutex, std::try_to_lock);
  if (!lock.owns_lock())
    return;

  // Only send message if the reporter is connected
  if (mState != ConnectionState::Connected)
    return;

  if (!sendMessage(event))
    disconnect();
}

bool MakiExecutionReporter::ensureConnected()
{
  switch (mState)
  {
    case ConnectionState::Connected: return true;
    case ConnectionState::Connecting: return checkConnection();
    case ConnectionState::Disconnected: return connectToServer();
  }
  return false;
}

bool MakiExecutionReporter::connectToServer()
{
  const auto now = std::chrono::steady_clock::now();

  // Avoid repeatedly attempting to connect when MAKI is offline.
  if (now < mNextConnectionAttempt)
    return false;

  mNextConnectionAttempt = now + RECONNECT_INTERVAL;

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(mPort);

  // Numeric IPv4 addresses only, avoiding blocking DNS resolution.
  if (::inet_pton(AF_INET, mHost.c_str(), &address.sin_addr) != 1)
    return false;

  mSocket = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);

  if (mSocket < 0)
    return false;

  const auto result = ::connect(mSocket, reinterpret_cast<sockaddr*>(&address), sizeof(address));

  if (result == 0)
  {
    mState = ConnectionState::Connected;
    return true;
  }

  if (errno == EINPROGRESS)
  {
    mState = ConnectionState::Connecting;
    mConnectionDeadline = now + CONNECTION_TIMEOUT;

    return checkConnection();
  }

  disconnect();

  return false;
}

bool MakiExecutionReporter::checkConnection()
{
  if (mSocket < 0)
    return false;

  if (std::chrono::steady_clock::now() >= mConnectionDeadline)
  {
    disconnect();
    return false;
  }

  pollfd descriptor{};

  descriptor.fd = mSocket;
  descriptor.events = POLLOUT;

  // Zero timeout: never wait for the connection.
  const auto result = ::poll(&descriptor, 1, 0);

  if (result == 0)
    return false;

  if (result < 0)
  {
    if (errno != EINTR)
      disconnect();

    return false;
  }

  int error = 0;
  socklen_t length = sizeof(error);

  if (::getsockopt(mSocket, SOL_SOCKET, SO_ERROR, &error, &length) < 0 || error != 0 || (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)))
  {
    disconnect();
    return false;
  }

  if (!(descriptor.revents & POLLOUT))
    return false;

  mState = ConnectionState::Connected;

  return true;
}

bool MakiExecutionReporter::sendMessage(const ExecutionEvent& event)
{
  const auto* data =
  reinterpret_cast<const char*>(&event);

  std::size_t offset = 0;

  while (offset < sizeof(ExecutionEvent))
  {
    const auto sent = ::send(
      mSocket,
      data + offset,
      sizeof(ExecutionEvent) - offset,
                             MSG_NOSIGNAL);

    if (sent <= 0)
      return false;

    offset += static_cast<std::size_t>(sent);
  }

  return true;
}

void MakiExecutionReporter::disconnect()
{
  if (mSocket >= 0)
  {
    ::close(mSocket);
    mSocket = -1;
  }

  mState = ConnectionState::Disconnected;
}

}  // namespace maki
)";
}

std::string RosEmitter::emitGlueHeader(const Capability& cap) const
{
  std::ostringstream ss;

  ss << "#pragma once\n\n";
  ss << "#include <string>\n";
  ss << "#include \"a_" << cap.name << ".hh\"\n";
  ss << "#include \"types.hh\"\n\n";

  ss << "class " << cap.className << " : public skel::" << cap.className << "\n";
  ss << "{\n";
  ss << "public:\n";
  ss << "  " << cap.className << "(dzn::locator const& locator);\n";
  ss << "  ~" << cap.className << "() override = default;\n";
  ss << "  void start();\n\n";

  for (const auto& port : actionPorts(cap))
  {
    ss << "  Result " << port.port << "_trigger() override;\n";
    ss << "  Result " << port.port << "_abort() override;\n";
    ss << "  Result " << port.port << "_reset() override;\n";
  }

  ss << "\nprivate:\n";
  ss << "  std::string mActivePort;\n";
  ss << "};\n";

  return ss.str();
}

std::string RosEmitter::emitGlueSource(const Capability& cap) const
{
  std::ostringstream ss;

  ss << "#include \"" << cap.className << ".hh\"\n";
  ss << "#include \"supervisor.hh\"\n";
  ss << "#include \"maki_reporter.hh\"\n";
  ss << "#include <dzn/pump.hh>\n";
  ss << "#include <iostream>\n\n";

  // We need to include the mapped ros types
  std::set<std::string> includes;
  auto argumentToInclude = [this, &includes](const ir::Event* event) {
    if (!event)
      return;

    for (const auto& arg : event->arguments)
      if (auto file = mRosMapper->includeFor(arg.type))
        includes.insert(*file);
    ;
  };

  for (const auto& action : cap.actions)
  {
    argumentToInclude(action.trigger);
    argumentToInclude(action.onAbort);
    argumentToInclude(action.onReturn);
    argumentToInclude(action.onError);
  }

  if (!includes.empty())
    ss << "// ROS types ================================\n";

  for (const auto& inc : includes)
    ss << "#include <" << inc << ">\n";

  if (!includes.empty())
    ss << "\n";

  ss << cap.className << "::" << cap.className << "(dzn::locator const& locator)\n";
  ss << "  : skel::" << cap.className << "(locator)\n";
  ss << "{\n}\n\n";

  ss << "void " << cap.className << "::start()\n";
  ss << "{\n";
  ss << "  auto supervisor = dzn_locator.get<std::shared_ptr<Supervisor>>();\n";
  ss << "  if (!supervisor)\n";
  ss << "    return;\n\n";

  const auto ports = actionPorts(cap);
  for (const auto& action : cap.actions)
  {
    if (!action.trigger)
      continue;

    // Find only the call sites that invoke THIS action.
    std::vector<const CallSite*> actionCalls;

    for (const auto* call : cap.calls)
    {
      if (!call)
        continue;

      if (call->target == action.trigger->symbol)
        actionCalls.push_back(call);
    }

    // onReturn
    if (action.onReturn)
    {
      if (!isTriggerEnabled(action.onReturn, ports))
        continue;

      ss << "  supervisor->" << cap.name << "_" << action.onReturn->name << " = [this, supervisor](" << argDecls(action.onReturn->arguments) << ") {\n";
      ss << "    auto& pump = dzn_locator.get<dzn::pump>();\n";
      ss << "    pump([this, supervisor" << argNames(action.onReturn->arguments, true) << "] {\n";
      ss << "      const auto activePort = mActivePort;\n";
      ss << std::format("      RCLCPP_INFO(supervisor->get_logger(), \"onReturn outside: {} %s\", activePort.c_str());\n", action.onReturn->name);

      bool first = true;
      for (const auto* call : actionCalls)
      {
        ss << (first ? "      if" : "      else if") << " (activePort == \"" << call->targetPort << "\")\n";
        ss << "      {\n";

        // Clear only if this callback actually belongs to the currently active port.
        ss << "        mActivePort.clear();\n";

        const auto count = std::min(call->outputSlots.size(), action.onReturn->arguments.size());
        for (size_t i = 0; i < count; ++i)
          ss << "        dzn_locator.get<Blackboard>().set(\"" << call->outputSlots[i] << "\", " << action.onReturn->arguments[i].name << ");\n";

        const auto emitterBase = std::format("sut.{}.{}.trigger", cap.name, call->targetPort);
        ss << "        dzn_locator.get<maki::MakiExecutionReporter>().report(maki::ExecutionEvent{\"Dezyne\", \"dezyne\", \"event\", \"" << emitterBase
           << "\", maki::ExecutionState::Succeeded});\n";

        ss << "        " << call->targetPort << "_success();\n";
        ss << "      }\n";
        first = false;
      }

      ss << std::format("      RCLCPP_INFO(supervisor->get_logger(), \"onReturn after outside: {} %s\", mActivePort.c_str());\n", action.onReturn->name);
      ss << "    });\n";
      ss << "  };\n\n";
    }

    // onError
    if (action.onError)
    {
      if (!isTriggerEnabled(action.onError, ports))
        continue;

      ss << "  supervisor->" << cap.name << "_" << action.onError->name << " = [this, supervisor](" << argDecls(action.onError->arguments) << ") {\n";
      ss << "    auto& pump = dzn_locator.get<dzn::pump>();\n";
      ss << "    pump([this, supervisor" << argNames(action.onError->arguments, true) << "] {\n";
      ss << "      const auto activePort = mActivePort;\n";
      ss << std::format("      RCLCPP_INFO(supervisor->get_logger(), \"onError outside: {} %s\", activePort.c_str());\n", action.onError->name);

      bool first = true;
      for (const auto* call : actionCalls)
      {
        ss << (first ? "      if" : "      else if") << " (activePort == \"" << call->targetPort << "\")\n";
        ss << "      {\n";
        ss << "        mActivePort.clear();\n";

        const auto count = std::min(call->outputSlots.size(), action.onError->arguments.size());
        for (size_t i = 0; i < count; ++i)
          ss << "        dzn_locator.get<Blackboard>().set(\"" << call->outputSlots[i] << "\", " << action.onError->arguments[i].name << ");\n";

        const auto emitterBase = std::format("sut.{}.{}.trigger", cap.name, call->targetPort);
        ss << "        dzn_locator.get<maki::MakiExecutionReporter>().report(maki::ExecutionEvent{\"Dezyne\", \"dezyne\", \"event\", \"" << emitterBase
           << "\", maki::ExecutionState::Failed});\n";

        ss << "        " << call->targetPort << "_failure();\n";
        ss << "      }\n";

        first = false;
      }

      ss << std::format("      RCLCPP_INFO(supervisor->get_logger(), \"onError after outside: {} %s\", mActivePort.c_str());\n", action.onError->name);
      ss << "    });\n";
      ss << "  };\n\n";
    }
  }
  ss << "}\n\n";

  for (const auto& port : ports)
  {
    ss << "Result " << cap.className << "::" << port.port << "_trigger()\n";
    ss << "{\n";
    ss << "  auto supervisor = dzn_locator.get<std::shared_ptr<Supervisor>>();\n";
    ss << "  if (!supervisor)\n";
    ss << "    return Result::Failure;\n\n";

    ss << std::format("  RCLCPP_INFO(supervisor->get_logger(), \"Trigger before: {}\");\n", port.port);
    if (!port.event)
    {
      ss << "  // No event for port\n";
      ss << "  return Result::Failure;\n";
    }
    else if (port.event->kind == ir::EventKind::Trigger || port.event->kind == ir::EventKind::In)
    {
      if (!port.call)
      {
        // Dezyne creates at least one provided action port even for an unused
        // event. The override must exist, but there is no KODA call binding.
        ss << "  // No koda binding available;\n";
        ss << "  return Result::Failure;\n";
      }
      else
      {
        // Report the start
        const auto emitterBase = std::format("sut.{}.{}.trigger", cap.name, port.port);
        // Do not emit this for sync events
        if (port.event->kind == ir::EventKind::Trigger)
          ss << "  dzn_locator.get<maki::MakiExecutionReporter>().report(maki::ExecutionEvent{\"Dezyne\", \"dezyne\", \"event\", \"" << emitterBase
             << "\", maki::ExecutionState::Started});\n";

        ss << "  mActivePort = \"" << port.port << "\";\n";
        ss << "  auto result = supervisor->" << cap.name << port.event->name << "(" << emitCallArguments(cap, port) << ");\n";
        ss << std::format("  RCLCPP_INFO(supervisor->get_logger(), \"Trigger after: {}\");\n", port.port);
        ss << "  return result;\n";
      }
    }
    ss << "}\n\n";

    for (const auto& action : cap.actions)
    {
      if (!action.trigger || action.trigger->name != port.event->name)
        continue;

      // Preserve the old external-interface lifecycle semantics. Explicit KODA
      // abort calls use their own Abort event port above.
      ss << "Result " << cap.className << "::" << port.port << "_abort()\n";
      ss << "{\n";
      if (action.onAbort)
      {
        ss << "  auto supervisor = dzn_locator.get<std::shared_ptr<Supervisor>>();\n";
        ss << "  if (!supervisor)\n";
        ss << "    return Result::Failure;\n\n";
        ss << std::format("  RCLCPP_INFO(supervisor->get_logger(), \"Abort before: {}\");\n", port.port);
        ss << "  auto result = supervisor->" << cap.name << action.onAbort->name << "();\n";
        ss << std::format("  RCLCPP_INFO(supervisor->get_logger(), \"Abort after: {}\");\n", port.port);
        ss << "  return result;";
      }
      else
      {
        ss << "  return Result::Success;\n";
      }

      ss << "}\n\n";
    }

    ss << "Result " << cap.className << "::" << port.port << "_reset()\n";
    ss << "{\n  return Result::Success;\n}\n\n";
  }

  return ss.str();
}

std::string RosEmitter::emitCallArguments(const Capability& capability, const PortBinding& port) const
{
  if (!port.event)
    return {};

  if (!port.call)
    return {};

  std::ostringstream ss;
  for (size_t i = 0; i < port.event->arguments.size(); ++i)
  {
    ss << (i == 0 ? "\n" : ",\n") << "    ";
    if (i < port.call->inputSlots.size() && port.call->inputSlots[i])
    {
      ss << "dzn_locator.get<Blackboard>().get<" << cppType(port.event->arguments[i].type) << ">(\"" << *port.call->inputSlots[i] << "\")";
      continue;
    }

    if (i < port.call->arguments.size())
    {
      ss << emitExpression(port.call->arguments[i]);
      continue;
    }

    ss << "{}";
  }

  return ss.str();
}

bool RosEmitter::isTriggerEnabled(const ir::Event* event, const std::vector<PortBinding>& ports) const
{
  if (!event)
    return false;

  auto symbol = mSymbols->get(event->symbol);
  if (!symbol)
    return false;

  auto trigger = mSymbols->eventOfAction(symbol->owner, symbol->actionId, "Trigger");
  if (!trigger)
    return false;

  auto port = std::ranges::find_if(ports, [trigger](const PortBinding& port) { return trigger->name == port.event->name; });

  return port != ports.end();
}

std::string RosEmitter::emitExpression(const ir::PExpression& expression) const
{
  if (!expression)
  {
    LOG_WARNING("No expression provided");
    return "{}";
  }

  // Add support for other types
  if (const auto* literal = std::get_if<ir::Expression::Literal>(&expression->value); literal)
  {
    const auto type = literal->type.toString();
    if (type == "string" || type == "bytes")
      return std::format("\"{}\"", literal->text);

    return literal->text;
  }
  else if (const auto* ref = std::get_if<ir::Expression::Reference>(&expression->value); ref)
  {
    LOG_WARNING("We should not have gotten a reference at ths stage.");
    return std::format("/* Unknown reference to symbol {}*/{{}}", ref->symbol);
  }
  else if (const auto* binary = std::get_if<ir::Expression::Binary>(&expression->value); binary)
  {
    auto lhs = emitExpression(binary->lhs);
    auto rhs = emitExpression(binary->rhs);
    return std::format("{} {} {}", lhs, binary->op, rhs);
  }
  else if (const auto* list = std::get_if<ir::Expression::ListLiteral>(&expression->value); list)
  {
    std::string result = "[";
    bool first = true;
    for (const auto& value : list->fields)
    {
      if (!first)
        result += ", ";
      result += emitExpression(value);
      first = false;
    }

    return result + "]";
  }
  else if (const auto* map = std::get_if<ir::Expression::MapLiteral>(&expression->value); map)
  {
    std::string result = "{";
    bool first = true;
    for (const auto& field : map->fields)
    {
      if (!first)
        result += ", ";
      result += std::format("{{{}, {}}}", emitExpression(field.key), emitExpression(field.value));
      first = false;
    }

    return result + "}";
  }
  else if (const auto* record = std::get_if<ir::Expression::RecordLiteral>(&expression->value); record)
  {
    std::string result = "{";
    bool first = true;
    for (const auto& field : record->fields)
    {
      if (!first)
        result += ", ";
      result += std::format(".{} = {}", field.name, emitExpression(field.value));
      first = false;
    }

    return result + "}";
  }
  else if (const auto* unary = std::get_if<ir::Expression::Unary>(&expression->value); unary)
  {
    return emitExpression(unary->value);
  }
  else
  {
    LOG_WARNING("Unhandled expression in ros emmiter: {}", expression->value.index());
  }

  // References should have been resolved to a blackboard slot by semantic
  // analysis. Keeping this loud makes missing lowering visible immediately.
  return "/* unresolved non-literal expression */ {}";
}

std::string RosEmitter::emitRosValue(const types::TypeReference& type, const ir::PExpression& expression, const std::string& variableName,
                                     const std::string& indent) const
{
  LOG_DEBUG("Emitting ros value for: {} of type {}", type.toString(), koda::types::toString(type.kind()));
  std::ostringstream ss;

  const auto mapping = mRosMapper->resolve(type);
  if (!mapping)
    return {};

  ss << std::format("{}{} {};\n", indent, mapping->cppType, variableName);

  const auto values = flattenRecordValue(type, expression, "");
  for (const auto& value : values)
  {
    auto target = mRosMapper->targetField(type, value.path);
    if (!target)
    {
      LOG_WARNING("No ROS field mapping for '{}.{}'", type.toString(), value.path);
      continue;
    }

    ss << std::format("{}{}.{} = {};\n", indent, variableName, *target, emitExpression(value.value));
  }

  return ss.str();
}

std::vector<RosEmitter::FlatValue> RosEmitter::flattenRecordValue(const types::TypeReference& type, const ir::PExpression& expression,
                                                                  const std::string& prefix) const
{
  std::vector<FlatValue> result;
  if (!expression)
    return result;

  const auto* definition = mTypeRegistry.resolve(type);
  if (!definition)
    return result;

  const auto* record = std::get_if<ir::Expression::RecordLiteral>(&expression->value);
  if (!record)
  {
    result.push_back({.path = prefix, .value = expression});
    return result;
  }

  const auto rfields = mTypeRegistry.fieldsOf(*definition);
  for (const auto& fieldValue : record->fields)
  {
    const auto field = std::ranges::find_if(rfields, [fieldValue](const types::FieldDefinition& def) { return def.name == fieldValue.name; });
    if (field == rfields.end())
      continue;

    const auto path = prefix.empty() ? fieldValue.name : prefix + "." + fieldValue.name;
    auto nested = flattenRecordValue(field->type, fieldValue.value, path);
    result.insert(result.end(), nested.begin(), nested.end());
  }

  return result;
}

std::string RosEmitter::cppType(const types::TypeReference& type) const
{
  if (!mRosMapper)
    return "/* Mapper is not initialized */ {}";

  const auto cpp = mRosMapper->cppType(type);
  if (!cpp)
    LOG_WARNING("Failed to map: {}", type.toString());

  // Just return the actual type in case the mapping fails
  return cpp.value_or(type.toString());
}

std::string RosEmitter::argDecls(const std::vector<ir::Argument>& args) const
{
  std::ostringstream ss;

  for (size_t i = 0; i < args.size(); ++i)
  {
    if (i > 0)
      ss << ", ";

    ss << cppType(args[i].type) << " " << args[i].name;
  }

  return ss.str();
}

std::string RosEmitter::argNames(const std::vector<ir::Argument>& args, bool startWithComma) const
{
  std::ostringstream ss;
  for (size_t i = 0; i < args.size(); ++i)
  {
    if (i > 0 || startWithComma)
      ss << ", ";

    ss << args[i].name;
  }

  return ss.str();
}

std::string RosEmitter::callbackType(const ir::Event& event) const
{
  return "std::function<void(" + argDecls(event.arguments) + ")>";
}

std::string RosEmitter::cppName(std::string value)
{
  if (value.empty())
    return "GeneratedCapability";

  value = identifier(std::move(value));
  if (!value.empty())
    value[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(value[0])));

  return value;
}

std::string RosEmitter::identifier(std::string value)
{
  value.erase(std::remove_if(value.begin(), value.end(), [](char c) { return !(std::isalnum(static_cast<unsigned char>(c)) || c == '_'); }), value.end());

  return value;
}

std::string RosEmitter::lower(std::string value)
{
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

VoidResult RosEmitter::writeFile(const std::filesystem::path& path, const std::string& text)
{
  try
  {
    std::filesystem::create_directories(path.parent_path());

    std::ofstream out(path);
    if (!out)
      return VoidResult::Failed("Could not write file: " + path.string());

    out << text;
    mGeneratedFiles.push_back(path.string());
    return {};
  } catch (const std::exception& e)
  {
    return VoidResult::Failed(e.what());
  }
}

std::string RosEmitter::emitCMakeLists() const
{
  std::ostringstream ss;

  ss << "cmake_minimum_required(VERSION 3.8)\n";
  ss << "project(" << lower(mOptions.packageName) << ")\n\n";
  ss << "set(CMAKE_CXX_STANDARD 17)\n";
  ss << "set(CMAKE_CXX_STANDARD_REQUIRED ON)\n";
  ss << "set(CMAKE_EXPORT_COMPILE_COMMANDS ON)\n\n";

  ss << "if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES \"Clang\")\n";
  ss << "  add_compile_options(-Wall -Wextra -Wpedantic)\n";
  ss << "endif()\n\n";

  ss << "# find dependencies\n";
  ss << "find_package(ament_cmake REQUIRED)\n";

  ss << "# Added\n";
  for (const auto& dep : mDependencies)
    ss << "find_package(" << dep << " REQUIRED)\n";

  for (const auto& dep : mCmakeDeps)
    ss << "find_package(" << dep << " REQUIRED)\n";

  ss << "\nfile(GLOB SOURCES \"${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc\")\n\n";
  ss << "add_executable(${PROJECT_NAME} src/main.cpp ${SOURCES})\n";
  ss << "target_include_directories(${PROJECT_NAME} PRIVATE include include/dzn)\n";
  ss << "ament_target_dependencies(${PROJECT_NAME}\n";
  for (const auto& dep : mDependencies)
    ss << "  " << dep << "\n";
  for (const auto& dep : mCmakeDeps)
    ss << "  " << dep << "\n";
  ss << ")\n\n";

  ss << "install(TARGETS ${PROJECT_NAME} DESTINATION lib/${PROJECT_NAME})\n";
  ss << "install(DIRECTORY config launch DESTINATION share/${PROJECT_NAME})\n";
  ss << "install(DIRECTORY include/ DESTINATION include/)\n\n";

  ss << "ament_export_include_directories(include)\n";
  ss << "ament_package()\n";

  return ss.str();
}

std::string RosEmitter::emitPackageXml() const
{
  std::ostringstream ss;

  ss << "<?xml version=\"1.0\"?>\n";
  ss << "<package format=\"3\">\n";
  ss << "  <name>" << lower(mOptions.packageName) << "</name>\n";
  ss << "  <version>0.0.0</version>\n";
  ss << "  <description>" << mOptions.packageDescription << "</description>\n";
  ss << "  <maintainer email=\"todo@todo.com\">TODO</maintainer>\n";
  ss << "  <license>Apache-2.0</license>\n\n";
  ss << "  <buildtool_depend>ament_cmake</buildtool_depend>\n\n";

  for (const auto& dep : mDependencies)
    ss << "  <depend>" << dep << "</depend>\n";
  ss << "\n";

  for (const auto& dep : mPackageDeps)
    ss << "  <depend>" << dep << "</depend>\n";
  ss << "\n";

  ss << "  <exec_depend>ros2launch</exec_depend>\n";
  ss << "  <export><build_type>ament_cmake</build_type></export>\n";
  ss << "</package>\n";

  return ss.str();
}

std::string RosEmitter::emitMainCpp() const
{
  std::ostringstream ss;

  ss << "#include <iostream>\n";
  ss << "#include <memory>\n";
  ss << "#include <rclcpp/rclcpp.hpp>\n\n";
  ss << "#include \"supervisor.hh\"\n";
  ss << "#include \"maki_reporter.hh\"\n";
  ss << "#include \"blackboard.hh\"\n\n";

  for (const auto& task : mTasks)
    ss << std::format("#include \"{}.hh\"\n", task.name);
  ss << "\n";

  ss << "std::ostream nullstream(nullptr);\n";
  ss << "dzn::runtime runtime;\n";
  ss << "dzn::locator locator;\n\n";

  ss << "void populateBlackboard(Blackboard& blackboard)\n";
  ss << "{\n";
  for (const auto& component : mProgram->components)
  {
    for (const auto& variable : component.variables)
    {
      if (!variable.initial)
        continue;

      if (!variable.slot)
        continue;

      // Let's add some context protection
      ss << "  {\n";
      const std::string indent = "    ";  // Hopefully the compiler optizes this away
      const std::string varName = lower(variable.name);
      const std::string rosValue = emitRosValue(variable.type, variable.initial, varName, indent);
      if (component.kind == ir::ComponentKind::Task)
        ss << emitRosValue(variable.type, variable.initial, varName, indent);
      else
        ss << std::format("  {} {} = {};\n", cppType(variable.type), varName, emitExpression(variable.initial));

      ss << std::format("{}blackboard.set(\"{}\", {});\n", indent, *variable.slot, varName);
      ss << "  }\n";
    }
  }
  ss << "}\n\n";
  ss << "int main(int argc, char** argv)\n";
  ss << "{\n";
  ss << "  rclcpp::init(argc, argv);\n";
  ss << "  Blackboard blackboard;\n";
  ss << "  maki::MakiExecutionReporter reporter;\n";
  ss << "  auto node = std::make_shared<Supervisor>();\n";
  for (const auto& task : mTasks)
  {
    ss << std::format("  auto system = std::make_shared<{}>(\n", task.className);
    ss << "    locator.set(runtime).set(nullstream).set(node).set(blackboard).set(reporter));\n";
  }
  ss << "\n";
  ss << "  if (!reporter.ensureConnected())\n";
  ss << "    std::cout << \"Running without report\" << std::endl;\n ";

  ss << "  // Populate the blackboard with the mission parameters\n";
  ss << "  populateBlackboard(blackboard);\n\n";
  ss << "  system->api.out.success = [] {\n";
  ss << "    std::cout << \"Task succeeded\" << std::endl;\n ";
  ss << "  };\n";
  ss << "  system->api.out.failure = [] {\n";
  ss << "    std::cout << \"Task failed\" << std::endl;\n ";
  ss << "  };\n";

  for (const auto& cap : mCapabilities)
    if (!cap.actions.empty())
      ss << std::format("  system->{}.start();\n", cap.name);

  ss << "\n";

  ss << "  node->started = [system] {\n";
  ss << "    std::cout << \"Node started\" << std::endl;\n ";
  ss << "    system->api.in.trigger();\n";
  ss << "  };\n\n";

  ss << "  rclcpp::executors::MultiThreadedExecutor exec;\n";
  ss << "  exec.add_node(node);\n";
  ss << "  exec.spin();\n\n";
  ss << "  rclcpp::shutdown();\n";
  ss << "  return 0;\n";
  ss << "}\n";

  return ss.str();
}

std::string RosEmitter::emitLaunchPy() const
{
  std::ostringstream ss;

  // We need to wait a bit when launching with a simulator
  ss << "from launch.actions import TimerAction\n";

  ss << "from pathlib import Path\n";
  ss << "from launch import LaunchDescription\n";
  ss << "from launch_ros.actions import Node\n";
  ss << "from ament_index_python.packages import get_package_share_directory\n\n";
  if (mOptions.singleLaunch)
  {
    for (const auto& cap : mCapabilities)
      for (const auto& node : cap.launchIncludes)
        ss << node << "\n";
  }

  ss << "def generate_launch_description():\n";
  ss << "    pkg_share = Path(get_package_share_directory('" << lower(mOptions.packageName) << "'))\n";
  ss << "    params = str(pkg_share / 'config' / 'params.yaml')\n\n";

  if (mOptions.singleLaunch)
  {
    ss << "    workspace = Path('/home/felaze/ros2_ws')\n";
    for (const auto& cap : mCapabilities)
    {
      for (const auto& node : cap.launchDescriptions)
        ss << "    " << node << "\n";
      ss << "\n";
    }

    if (mOptions.simulation)
    {
      ss << "    gazebo = IncludeLaunchDescription(\n";
      ss << "            PythonLaunchDescriptionSource(\n";
      ss << "                PathJoinSubstitution([\n";
      ss << "                    FindPackageShare('turtlebot3_manipulation_gazebo'),\n";
      ss << "                    'launch',\n";
      ss << "                    'gazebo.launch.py',\n";
      ss << "                ])\n";
      ss << "            ),\n";
      ss << "            launch_arguments={\n";
      ss << "                'world': str(workspace / 'world' / 'aruco_world.world'),\n";
      ss << "                'use_sim_time': 'true',\n";
      ss << "            }.items(), )\n\n";
    }

    ss << "    supervisor = TimerAction(\n";
    ss << std::format("        period={:.2f},\n", mOptions.startWait);
    ss << "        actions=[\n";
    ss << "          Node(\n";
    ss << "            package='" << lower(mOptions.packageName) << "',\n";
    ss << "            executable='" << lower(mOptions.packageName) << "',\n";
    ss << "            name='supervisor',\n";
    ss << "            output='screen',\n";
    ss << "            emulate_tty=True,\n";
    ss << "            parameters=[params],\n";
    ss << "          )\n";
    ss << "        ])\n";
  }
  else
  {
    ss << "    supervisor = Node(\n";
    ss << "            package='" << lower(mOptions.packageName) << "',\n";
    ss << "            executable='" << lower(mOptions.packageName) << "',\n";
    ss << "            name='supervisor',\n";
    ss << "            output='screen',\n";
    ss << "            parameters=[params])\n\n";
  }

  ss << "    return LaunchDescription([\n";
  if (mOptions.singleLaunch)
  {
    for (const auto& cap : mCapabilities)
      for (const auto& node : cap.launchNodes)
        ss << "      " << node << ",\n";

    if (mOptions.simulation)
      ss << "      gazebo,\n";
  }
  ss << "      supervisor,\n";
  ss << "    ])\n";

  return ss.str();
}

std::string RosEmitter::emitExtraLaunchPy() const
{
  std::ostringstream ss;

  ss << "from pathlib import Path\n";
  ss << "from launch import LaunchDescription\n";
  for (const auto& cap : mCapabilities)
    for (const auto& node : cap.launchIncludes)
      ss << node << "\n";
  ss << "from ament_index_python.packages import get_package_share_directory\n\n";

  ss << "def generate_launch_description():\n";
  ss << "    workspace = Path('/home/felaze/ros2_ws')\n";

  for (const auto& cap : mCapabilities)
  {
    for (const auto& node : cap.launchDescriptions)
      ss << "    " << node << "\n";
    ss << "\n";
  }

  if (mOptions.simulation)
  {
    ss << "    gazebo = IncludeLaunchDescription(\n";
    ss << "            PythonLaunchDescriptionSource(\n";
    ss << "                PathJoinSubstitution([\n";
    ss << "                    FindPackageShare('turtlebot3_manipulation_gazebo'),\n";
    ss << "                    'launch',\n";
    ss << "                    'gazebo.launch.py',\n";
    ss << "                ])\n";
    ss << "            ),\n";
    ss << "            launch_arguments={\n";
    ss << "                'world': str(workspace / 'world' / 'aruco_world.world'),\n";
    ss << "                'use_sim_time': 'true',\n";
    ss << "            }.items(), )\n\n";
  }

  ss << "    return LaunchDescription([\n";
  for (const auto& cap : mCapabilities)
    for (const auto& node : cap.launchNodes)
      ss << "      " << node << ",\n";

  if (mOptions.simulation)
    ss << "      gazebo,\n";

  ss << "    ])\n";

  return ss.str();
}

std::string RosEmitter::emitParamsYaml() const
{
  std::ostringstream ss;

  ss << "supervisor:\n";
  ss << "  ros__parameters:\n";

  for (const auto& cap : mCapabilities)
    for (const auto& p : cap.configParams)
      ss << "    " << p << "\n";

  // TODO: This should be a global option
  ss << "    use_sim_time: true\n";

  return ss.str();
}

std::pair<std::string, std::string> RosEmitter::createThread(const std::string& id) const
{
  const std::string varName = std::format("{}_thread", id);
  return std::make_pair(varName, std::format("  auto& {} = {}[\"{}\"];\n"
                                             "  if ({}.joinable())\n"
                                             "    {}.join();\n",
                                             varName, mOptions.taskThread, id, varName, varName));
}

// TODO: All of these should be moved to their own plugins
void RosEmitter::collectDrive(Capability& cap)
{
  if (cap.actions.size() != 1)
    return;

  const auto* trigger = cap.actions.front().trigger;
  const auto* onReturn = cap.actions.front().onReturn;
  const auto* onError = cap.actions.front().onError;
  const auto* onAbort = cap.actions.front().onAbort;

  // ======================================================================================================
  // Include dependencies
  mCmakeDeps.insert("nav2_msgs");
  mCmakeDeps.insert("control_msgs");
  mCmakeDeps.insert("trajectory_msgs");
  mCmakeDeps.insert("tf2_geometry_msgs");

  // ======================================================================================================
  // Package xml dependencies
  mPackageDeps.insert("nav2_msgs");
  mPackageDeps.insert("control_msgs");
  mPackageDeps.insert("trajectory_msgs");
  mPackageDeps.insert("tf2_geometry_msgs");

  // ======================================================================================================
  // Includes - These are the necessary headers
  cap.supervisorIncludes.push_back("#include <geometry_msgs/msg/twist.hpp>");
  cap.supervisorIncludes.push_back("#include <geometry_msgs/msg/pose_stamped.hpp>");
  cap.supervisorIncludes.push_back("#include <geometry_msgs/msg/pose_with_covariance_stamped.hpp>");
  cap.supervisorIncludes.push_back("#include <nav2_msgs/action/navigate_to_pose.hpp>");
  cap.supervisorIncludes.push_back("#include <nav2_msgs/action/navigate_to_pose.hpp>");
  cap.supervisorIncludes.push_back("#include <tf2_geometry_msgs/tf2_geometry_msgs.hpp>");

  cap.supervisorIncludes.push_back("#include <mutex>");
  cap.supervisorIncludes.push_back("#include <condition_variable>");

  // ======================================================================================================
  // Members - These are the members needed for this capability
  cap.supervisorMembers.push_back("// Navigation goal stuff");
  cap.supervisorMembers.push_back("rclcpp_action::Client<nav2_msgs::action::NavigateToPose>::SharedPtr nav_client_;");
  cap.supervisorMembers.push_back("rclcpp_action::ClientGoalHandle<nav2_msgs::action::NavigateToPose>::SharedPtr current_goal_;");
  cap.supervisorMembers.push_back("// Initial pose stuff");
  cap.supervisorMembers.push_back("std::atomic<bool> got_amcl_pose_{false};");
  cap.supervisorMembers.push_back("std::atomic<bool> drive_running_{false};");
  cap.supervisorMembers.push_back("std::atomic<bool> drive_aborting_{false};");
  cap.supervisorMembers.push_back("std::mutex drive_mutex_;");
  cap.supervisorMembers.push_back("std::condition_variable drive_cv_;");
  cap.supervisorMembers.push_back("void publishInitialPose();");
  cap.supervisorMembers.push_back("rclcpp::Publisher<geometry_msgs::msg::PoseWithCovarianceStamped>::SharedPtr initialpose_pub_;\n");
  cap.supervisorMembers.push_back("rclcpp::Subscription<geometry_msgs::msg::PoseWithCovarianceStamped>::SharedPtr amcl_pose_sub_;");

  // ======================================================================================================
  // Constructor - These are the actions necessary for the correct construction of this capability
  cap.supervisorCtor.push_back("nav_client_ = ");
  cap.supervisorCtor.push_back(
    std::format("    rclcpp_action::create_client<nav2_msgs::action::NavigateToPose>(this, \"navigate_to_pose\", {});", mOptions.callbackGroup));
  cap.supervisorCtor.push_back("initialpose_pub_ = create_publisher<geometry_msgs::msg::PoseWithCovarianceStamped>(\"/initialpose\", 10);");
  cap.supervisorCtor.push_back("amcl_pose_sub_ = create_subscription<geometry_msgs::msg::PoseWithCovarianceStamped>(\"/amcl_pose\", 10,");
  cap.supervisorCtor.push_back("    [this](const geometry_msgs::msg::PoseWithCovarianceStamped::SharedPtr) {\n");
  cap.supervisorCtor.push_back("      got_amcl_pose_.store(true);");
  cap.supervisorCtor.push_back("      auto tmp = amcl_pose_sub_;");
  cap.supervisorCtor.push_back(std::format("      amcl_pose_sub_.reset(); }}, {});", mOptions.subscriptionOptions));

  // ======================================================================================================
  // Parameters - These are the paramaters needed for this capability
  cap.parameters.push_back("declare_parameter<bool>(\"from_start\", true);");
  cap.parameters.push_back("declare_parameter<std::string>(\"map_frame\", \"map\");");
  cap.parameters.push_back("declare_parameter<double>(\"initial_x\", 0.0);");
  cap.parameters.push_back("declare_parameter<double>(\"initial_y\", 0.0);");
  cap.parameters.push_back("declare_parameter<double>(\"initial_yaw\", 0.0);");

  cap.configParams.push_back("initial_x: -0.0252");
  cap.configParams.push_back("initial_y: -0.0276");
  cap.configParams.push_back("initial_yaw: 0.0");

  // ======================================================================================================
  // Start - Here we add any start up actions needed by this capability
  cap.supervisorStart.push_back("if (!nav_client_->wait_for_action_server(5s)) {");
  cap.supervisorStart.push_back("  RCLCPP_ERROR(get_logger(), \"Nav2 \'navigate_to_pose\' action not available.\");");
  cap.supervisorStart.push_back("  rclcpp::shutdown();");
  cap.supervisorStart.push_back("  return;");
  cap.supervisorStart.push_back("}");

  cap.supervisorStart.push_back("publishInitialPose();");
  cap.supervisorStart.push_back("rclcpp::sleep_for(std::chrono::seconds(5));");

  // ======================================================================================================
  // Methods - Here we add any methods that this capability might add to the supervisor
  // First the trigger
  cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, trigger->name, argDecls(trigger->arguments)));
  cap.supervisorMethods.push_back("{");
  cap.supervisorMethods.push_back("  auto frame_id = get_parameter(\"map_frame\").as_string();");
  cap.supervisorMethods.push_back(std::format("  auto goal_msg = {};", argNames(onReturn->arguments)));
  cap.supervisorMethods.push_back("  goal_msg.pose.header.stamp = now();");
  cap.supervisorMethods.push_back("  goal_msg.pose.header.frame_id = frame_id;\n");
  cap.supervisorMethods.push_back("  if (!nav_client_->wait_for_action_server(std::chrono::seconds(5)))");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    RCLCPP_ERROR(get_logger(), \"NavigateToPose action server not available\");");
  cap.supervisorMethods.push_back("    return Result::Failure;");
  cap.supervisorMethods.push_back("  }\n");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    std::lock_guard lock(drive_mutex_);");
  cap.supervisorMethods.push_back("    drive_running_ = true;");
  cap.supervisorMethods.push_back("    drive_aborting_ = false;");
  cap.supervisorMethods.push_back("  }");
  cap.supervisorMethods.push_back("  rclcpp_action::Client<nav2_msgs::action::NavigateToPose>::SendGoalOptions opts;");
  cap.supervisorMethods.push_back("  opts.goal_response_callback =");
  cap.supervisorMethods.push_back("      [this](auto gh) {");
  cap.supervisorMethods.push_back("        RCLCPP_INFO(this->get_logger(), gh ? \"Goal ACCEPTED\" : \"Goal REJECTED\");");
  cap.supervisorMethods.push_back("        current_goal_ = gh;");
  cap.supervisorMethods.push_back("      };");
  cap.supervisorMethods.push_back("  opts.result_callback =");
  cap.supervisorMethods.push_back(std::format("      [this{}{}](const auto& wr) {{", argNames(onReturn->arguments, true), argNames(onError->arguments, true)));
  cap.supervisorMethods.push_back("        RCLCPP_INFO(this->get_logger(), \"Result code=%d\", (int)wr.code);");
  cap.supervisorMethods.push_back("        bool aborting = false;");
  cap.supervisorMethods.push_back("        {");
  cap.supervisorMethods.push_back("          std::lock_guard lock(drive_mutex_);");
  cap.supervisorMethods.push_back("          drive_running_ = false;");
  cap.supervisorMethods.push_back("          aborting = drive_aborting_;");
  cap.supervisorMethods.push_back("        }");
  cap.supervisorMethods.push_back("        if (wr.code == rclcpp_action::ResultCode::CANCELED && aborting) {");
  cap.supervisorMethods.push_back("          RCLCPP_INFO(this->get_logger(), \"Aborted successfully\");");
  cap.supervisorMethods.push_back("          drive_cv_.notify_all();");
  cap.supervisorMethods.push_back("        } else if (wr.code != rclcpp_action::ResultCode::SUCCEEDED) {");
  cap.supervisorMethods.push_back(std::format("          if ({}_{})", cap.name, onError->name));
  cap.supervisorMethods.push_back(std::format("            {}_{}({});", cap.name, onError->name, argNames(onError->arguments)));
  cap.supervisorMethods.push_back("        } else {");
  cap.supervisorMethods.push_back(std::format("          if ({}_{})", cap.name, onReturn->name));
  cap.supervisorMethods.push_back(std::format("            {}_{}({}.pose);", cap.name, onReturn->name, argNames(onReturn->arguments)));
  cap.supervisorMethods.push_back("        }");
  cap.supervisorMethods.push_back("      };\n");
  cap.supervisorMethods.push_back("  nav_client_->async_send_goal(goal_msg, opts);");
  cap.supervisorMethods.push_back("  return Result::Success;");
  cap.supervisorMethods.push_back("}");

  // Then the abort
  if (onAbort)
  {
    cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, onAbort->name, argDecls(onAbort->arguments)));
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    std::lock_guard lock(drive_mutex_);");
    cap.supervisorMethods.push_back("    if (!current_goal_ || !drive_running_)");
    cap.supervisorMethods.push_back("      return Result::Success;\n");

    cap.supervisorMethods.push_back("    drive_aborting_ = true;");
    cap.supervisorMethods.push_back("  }\n");

    cap.supervisorMethods.push_back("  RCLCPP_INFO(this->get_logger(), \"Trying to abort\");");
    cap.supervisorMethods.push_back("  auto future = nav_client_->async_cancel_goal(current_goal_);");
    cap.supervisorMethods.push_back("  const auto status = future.wait_for(std::chrono::seconds(5));");
    cap.supervisorMethods.push_back("  if (status != std::future_status::ready)");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    RCLCPP_WARN(this->get_logger(), \"Timed out while cancelling navigation goal\");");
    cap.supervisorMethods.push_back("    return Result::Failure;");
    cap.supervisorMethods.push_back("  }\n");

    cap.supervisorMethods.push_back("  const auto response = future.get();");
    cap.supervisorMethods.push_back("  if (!response || response->goals_canceling.empty())");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    RCLCPP_WARN(this->get_logger(), \"Navigation goal could not be cancelled\");");
    cap.supervisorMethods.push_back("    return Result::Failure;");
    cap.supervisorMethods.push_back("  }\n");

    cap.supervisorMethods.push_back("  std::unique_lock lock(drive_mutex_);");
    cap.supervisorMethods.push_back("  const bool finished = drive_cv_.wait_for(lock, std::chrono::seconds(5), [this] { return !drive_running_; });");
    cap.supervisorMethods.push_back("  if (!finished)");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    RCLCPP_ERROR(get_logger(), \"Timed out waiting for canceled goal to finish\");");
    cap.supervisorMethods.push_back("    return Result::Failure;");
    cap.supervisorMethods.push_back("  }\n");

    cap.supervisorMethods.push_back("  current_goal_.reset();");
    cap.supervisorMethods.push_back("  return Result::Success;");
    cap.supervisorMethods.push_back("}\n");
  }

  // Initial position
  cap.supervisorMethods.push_back(std::format("void {}::publishInitialPose()", mOptions.supervisorClass));
  cap.supervisorMethods.push_back("{");
  cap.supervisorMethods.push_back("  const auto map_frame = get_parameter(\"map_frame\").as_string();");
  cap.supervisorMethods.push_back("  const double x = get_parameter(\"initial_x\").as_double();");
  cap.supervisorMethods.push_back("  const double y = get_parameter(\"initial_y\").as_double();");
  cap.supervisorMethods.push_back("  const double yaw = get_parameter(\"initial_yaw\").as_double();\n");

  cap.supervisorMethods.push_back("  geometry_msgs::msg::PoseWithCovarianceStamped msg;");
  cap.supervisorMethods.push_back("  msg.header.stamp = now();");
  cap.supervisorMethods.push_back("  msg.header.frame_id = map_frame;");
  cap.supervisorMethods.push_back("  msg.pose.pose.position.x = x;");
  cap.supervisorMethods.push_back("  msg.pose.pose.position.y = y;");
  cap.supervisorMethods.push_back("  msg.pose.pose.position.z = 0.0;");
  cap.supervisorMethods.push_back("  tf2::Quaternion q;");
  cap.supervisorMethods.push_back("  q.setRPY(0, 0, yaw);");
  cap.supervisorMethods.push_back("  msg.pose.pose.orientation = tf2::toMsg(q);\n");

  cap.supervisorMethods.push_back("  // Simple covariance: a bit of uncertainty in x/y/yaw (6x6, row-major)");
  cap.supervisorMethods.push_back("  // var(x)=0.25^2, var(y)=0.25^2, var(yaw)=(10deg)^2");
  cap.supervisorMethods.push_back("  const double var_xy = 0.25 * 0.25;");
  cap.supervisorMethods.push_back("  const double var_yaw = (10.0 * M_PI / 180.0) * (10.0 * M_PI / 180.0);");
  cap.supervisorMethods.push_back("  for (double& c : msg.pose.covariance)");
  cap.supervisorMethods.push_back("    c = 0.0;\n");

  cap.supervisorMethods.push_back("  msg.pose.covariance[0] = var_xy;    // x");
  cap.supervisorMethods.push_back("  msg.pose.covariance[7] = var_xy;    // y");
  cap.supervisorMethods.push_back("  msg.pose.covariance[35] = var_yaw;  // yaw (index 35)\n");

  cap.supervisorMethods.push_back("  // Publish a few times (helps in sim/launch races)");
  cap.supervisorMethods.push_back(
    "  RCLCPP_INFO(get_logger(), \"Publishing initial pose at(%.2f, %.2f, yaw = %.2f rad) in %s.\", x, y, yaw, map_frame.c_str());");
  cap.supervisorMethods.push_back("  for (int i = 0; i < 10; ++i)");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    msg.header.stamp = now();");
  cap.supervisorMethods.push_back("    initialpose_pub_->publish(msg);");
  cap.supervisorMethods.push_back("    rclcpp::sleep_for(std::chrono::milliseconds(100));");
  cap.supervisorMethods.push_back("  }\n");

  cap.supervisorMethods.push_back("  // Optional: wait briefly for AMCL to echo a pose once");
  cap.supervisorMethods.push_back("  auto deadline = now() + rclcpp::Duration::from_seconds(2.0);");
  cap.supervisorMethods.push_back("  while (!got_amcl_pose_.load() && now() < deadline)");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    rclcpp::sleep_for(std::chrono::milliseconds(50));");
  cap.supervisorMethods.push_back("  }\n");

  cap.supervisorMethods.push_back("  if (got_amcl_pose_.load())");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    RCLCPP_INFO(get_logger(), \"AMCL pose received after initialpose publish.\");");
  cap.supervisorMethods.push_back("    rclcpp::sleep_for(std::chrono::milliseconds(500));");
  cap.supervisorMethods.push_back("  }");
  cap.supervisorMethods.push_back("  else");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    RCLCPP_WARN(get_logger(), \"No / amcl_pose observed yet; continuing anyway.\");");
  cap.supervisorMethods.push_back("  }");
  cap.supervisorMethods.push_back("}\n");

  cap.launchNodes.push_back("navigation");

  cap.launchIncludes.insert("from launch.substitutions import PathJoinSubstitution");
  cap.launchIncludes.insert("from launch_ros.substitutions import FindPackageShare");
  cap.launchIncludes.insert("from launch.actions import IncludeLaunchDescription");
  cap.launchIncludes.insert("from launch.launch_description_sources import PythonLaunchDescriptionSource");

  cap.launchDescriptions.push_back("navigation = IncludeLaunchDescription(");
  cap.launchDescriptions.push_back("    PythonLaunchDescriptionSource(");
  cap.launchDescriptions.push_back("        PathJoinSubstitution([");
  cap.launchDescriptions.push_back("          FindPackageShare('turtlebot3_navigation2'),");
  cap.launchDescriptions.push_back("          'launch',");
  cap.launchDescriptions.push_back("          'navigation2.launch.py',");
  cap.launchDescriptions.push_back("        ])),");
  cap.launchDescriptions.push_back("    launch_arguments = {");
  cap.launchDescriptions.push_back(std::format("      'use_sim_time' : '{}',", mOptions.simulation ? "true" : "false"));
  cap.launchDescriptions.push_back("      'map' : str(workspace / 'turtlebot3_world_map.yaml'),");
  cap.launchDescriptions.push_back("      'params_file' : str(workspace / 'nav2_params.yaml'),");
  cap.launchDescriptions.push_back("    }.items(),)");
}

void RosEmitter::collectApproach(Capability& cap)
{
  if (cap.actions.size() != 1)
    return;

  const auto* trigger = cap.actions.front().trigger;
  const auto* onReturn = cap.actions.front().onReturn;
  const auto* onError = cap.actions.front().onError;
  const auto* onAbort = cap.actions.front().onAbort;

  // ======================================================================================================
  // Include dependencies
  mCmakeDeps.insert("sensor_msgs");
  mCmakeDeps.insert("nav_msgs");

  // ======================================================================================================
  // Package xml dependencies
  mPackageDeps.insert("sensor_msgs");
  mPackageDeps.insert("nav_msgs");

  cap.supervisorIncludes.push_back("#include <nav_msgs/msg/odometry.hpp>");

  // ======================================================================================================
  // Constructor - These are the actions necessary for the correct construction of this capability
  {
    cap.supervisorCtor.push_back("vel_pub_ = create_publisher<geometry_msgs::msg::Twist>(\"cmd_vel\", 10);");
    cap.supervisorCtor.push_back("odom_sub_ = create_subscription<nav_msgs::msg::Odometry>(");
    cap.supervisorCtor.push_back("    \"/odom\", rclcpp::QoS(50),");
    cap.supervisorCtor.push_back("    [this](const nav_msgs::msg::Odometry::SharedPtr msg) {");
    cap.supervisorCtor.push_back("      double x = msg->pose.pose.position.x;");
    cap.supervisorCtor.push_back("      double y = msg->pose.pose.position.y;");
    cap.supervisorCtor.push_back("      const auto& q = msg->pose.pose.orientation;");
    cap.supervisorCtor.push_back("      tf2::Quaternion tq(q.x, q.y, q.z, q.w);");
    cap.supervisorCtor.push_back("      double r, p, yaw;\n");
    cap.supervisorCtor.push_back("      tf2::Matrix3x3(tq).getRPY(r, p, yaw);");
    cap.supervisorCtor.push_back("      std::lock_guard<std::mutex> lk(odom_mtx_);");
    cap.supervisorCtor.push_back("      odom_pose_.x = x;");
    cap.supervisorCtor.push_back("      odom_pose_.y = y;");
    cap.supervisorCtor.push_back("      odom_pose_.yaw = yaw;");
    cap.supervisorCtor.push_back("      have_odom_ = true;");
    cap.supervisorCtor.push_back("    },");
    cap.supervisorCtor.push_back(std::format("    {});", mOptions.subscriptionOptions));
  }

  // ======================================================================================================
  // Members - These are the members needed for this capability
  {
    cap.supervisorMembers.push_back("std::mutex odom_mtx_;");
    cap.supervisorMembers.push_back("bool have_odom_{false};");
    cap.supervisorMembers.push_back("bool odom_aborting_{false};");
    cap.supervisorMembers.push_back("struct OdomPose { double x; double y; double yaw; };");
    cap.supervisorMembers.push_back("OdomPose odom_pose_{0.0, 0.0, 0.0};");
    cap.supervisorMembers.push_back("rclcpp::Publisher<geometry_msgs::msg::Twist>::SharedPtr vel_pub_;");
    cap.supervisorMembers.push_back("rclcpp::Subscription<nav_msgs::msg::Odometry>::SharedPtr odom_sub_;");

    cap.supervisorMembers.push_back("std::optional<geometry_msgs::msg::PoseStamped> lookupMarkerIn(const geometry_msgs::msg::PoseStamped& cam_pose, "
                                    "const std::string& target_frame);");
    cap.supervisorMembers.push_back("std::optional<OdomPose> getOdomPose();");
    cap.supervisorMembers.push_back("void stopBase();");
    cap.supervisorMembers.push_back("Result dockWithOdom(const geometry_msgs::msg::PoseStamped& cam_pose, double standoff_m, double timeout_s);");
    cap.supervisorMembers.push_back("Result undockWithOdom(double standoff_m, double timeout_s);");

    cap.supervisorMethods.push_back("template <typename T>");
    cap.supervisorMethods.push_back("static inline T clamp(T v, T lo, T hi)");
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  return std::max(lo, std::min(v, hi));");
    cap.supervisorMethods.push_back("}\n");
  }

  // ======================================================================================================
  // Parameters - These are the paramaters needed for this capability
  {
    cap.parameters.push_back("declare_parameter<double>(\"approach_distance\", 0.25);");
    cap.parameters.push_back("declare_parameter<double>(\"depart_distance\", 0.2);");

    cap.configParams.push_back("approach_distance: 0.4");
    cap.configParams.push_back("depart_distance: 0.2");
  }

  // ======================================================================================================
  // Methods - Here we add any methods that this capability might add to the supervisor
  // Trigger
  {
    cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, trigger->name, argDecls(trigger->arguments)));
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    std::lock_guard<std::mutex> lock(odom_mtx_);");
    cap.supervisorMethods.push_back("    odom_aborting_ = false;");
    cap.supervisorMethods.push_back("  }");
    cap.supervisorMethods.push_back("  if (approach)");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    auto pose_plan = lookupMarkerIn(pose, arm_mgi_->getPlanningFrame());");
    cap.supervisorMethods.push_back("    if (!pose_plan) return Result::Failure;\n");
    cap.supervisorMethods.push_back("    return dockWithOdom(*pose_plan, get_parameter(\"approach_distance\").as_double(), 20);");
    cap.supervisorMethods.push_back("  } else {");
    cap.supervisorMethods.push_back("    return undockWithOdom(get_parameter(\"depart_distance\").as_double(), 20);");
    cap.supervisorMethods.push_back("  }");
    cap.supervisorMethods.push_back("}");
  }

  // Abort
  if (onAbort)
  {
    cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, onAbort->name, argDecls(onAbort->arguments)));
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    std::lock_guard<std::mutex> lock(odom_mtx_);");
    cap.supervisorMethods.push_back("    odom_aborting_ = true;");
    cap.supervisorMethods.push_back("  }\n");

    cap.supervisorMethods.push_back("  return Result::Success;");
    cap.supervisorMethods.push_back("}");
  }

  // Extra
  {
    cap.supervisorMethods.push_back(std::format("std::optional<{}::OdomPose> {}::getOdomPose()", mOptions.supervisorClass, mOptions.supervisorClass));
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  std::lock_guard<std::mutex> lk(odom_mtx_);");
    cap.supervisorMethods.push_back("  if (!have_odom_)");
    cap.supervisorMethods.push_back("    return std::nullopt;\n");
    cap.supervisorMethods.push_back("  return odom_pose_;");
    cap.supervisorMethods.push_back("}\n");

    cap.supervisorMethods.push_back(std::format("void {}::stopBase()", mOptions.supervisorClass));
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  vel_pub_->publish(geometry_msgs::msg::Twist());");
    cap.supervisorMethods.push_back("}\n");

    cap.supervisorMethods.push_back(std::format("std::optional<geometry_msgs::msg::PoseStamped> {}::lookupMarkerIn(const "
                                                "geometry_msgs::msg::PoseStamped& cam_pose, const std::string& target_frame)",
                                                mOptions.supervisorClass));
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  RCLCPP_INFO(get_logger(),");
    cap.supervisorMethods.push_back("              \"Cam pose in(%s) target frame(%s) p = (%.3f, %.3f, %.3f) q = (%.3f, %.3f, %.3f, %.3f)\",");
    cap.supervisorMethods.push_back("              cam_pose.header.frame_id.c_str(), target_frame.c_str(),");
    cap.supervisorMethods.push_back("              cam_pose.pose.position.x, cam_pose.pose.position.y, cam_pose.pose.position.z,");
    cap.supervisorMethods.push_back(
      "              cam_pose.pose.orientation.x, cam_pose.pose.orientation.y, cam_pose.pose.orientation.z, cam_pose.pose.orientation.w);\n");

    cap.supervisorMethods.push_back("  try");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back(std::format("    auto out = {}.transform(cam_pose, target_frame, tf2::durationFromSec(0.2));", mOptions.tfBuffer));
    cap.supervisorMethods.push_back("    return out;");
    cap.supervisorMethods.push_back("  } catch (const tf2::TransformException& ex)");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    RCLCPP_ERROR(get_logger(), \"TF to planning frame failed : %s\", ex.what());");
    cap.supervisorMethods.push_back("    return std::nullopt;");
    cap.supervisorMethods.push_back("  }");
    cap.supervisorMethods.push_back("}\n");

    {
      cap.supervisorMethods.push_back(
        std::format("Result {}::dockWithOdom(const geometry_msgs::msg::PoseStamped& cam_pose, double standoff_m, double timeout_s)", mOptions.supervisorClass));
      cap.supervisorMethods.push_back("{");
      cap.supervisorMethods.push_back("  // 1. Get marker pose in odom frame");
      cap.supervisorMethods.push_back("  auto opt = lookupMarkerIn(cam_pose, \"odom\");");
      cap.supervisorMethods.push_back("  if (!opt)");
      cap.supervisorMethods.push_back("  {");
      cap.supervisorMethods.push_back("    RCLCPP_ERROR(get_logger(), \"Failed to convert to odom frame\");");
      cap.supervisorMethods.push_back("    return Result::Failure;");
      cap.supervisorMethods.push_back("  }\n");

      cap.supervisorMethods.push_back("  auto marker_in_odom = *opt;");
      cap.supervisorMethods.push_back("  auto current_pose = getOdomPose();");
      cap.supervisorMethods.push_back("  if (!current_pose)");
      cap.supervisorMethods.push_back("  {");
      cap.supervisorMethods.push_back("    RCLCPP_ERROR(get_logger(), \"Current pose is not available\");");
      cap.supervisorMethods.push_back("    return Result::Failure;");
      cap.supervisorMethods.push_back("  }\n");

      cap.supervisorMethods.push_back("  // 3. Control loop using odometry");
      auto [threadName, content] = createThread(cap.name);
      cap.supervisorMethods.push_back(content);
      cap.supervisorMethods.push_back(std::format("  {} = std::thread([this, cam_pose, standoff_m, timeout_s, marker_in_odom, current_pose] {{", threadName));
      cap.supervisorMethods.push_back("    rclcpp::Rate rate(20);");
      cap.supervisorMethods.push_back("    auto t0 = now();");
      cap.supervisorMethods.push_back("    const double vx = marker_in_odom.pose.position.x - current_pose->x;");
      cap.supervisorMethods.push_back("    const double vy = marker_in_odom.pose.position.y - current_pose->y;");
      cap.supervisorMethods.push_back("    const double target_yaw = std::atan2(vy, vx);");
      cap.supervisorMethods.push_back("    const double dist = std::hypot(vx, vy);");
      cap.supervisorMethods.push_back("    const double ux = vx / dist, uy = vy / dist;");
      cap.supervisorMethods.push_back("    const double target_x = marker_in_odom.pose.position.x - standoff_m * ux;");
      cap.supervisorMethods.push_back("    const double target_y = marker_in_odom.pose.position.y - standoff_m * uy;");
      cap.supervisorMethods.push_back(
        "    RCLCPP_INFO(get_logger(), \"Dock goal in odom : (%.3f, %.3f, %.1f°)\", target_x, target_y, target_yaw * 180 / M_PI);");
      cap.supervisorMethods.push_back("    RCLCPP_INFO(get_logger(), \"Position in odom : (%.3f, %.3f, %.1f°)\", current_pose->x, current_pose->y, "
                                      "current_pose->yaw * 180 / M_PI);\n");
      cap.supervisorMethods.push_back("    const double k_lin = 0.8;");
      cap.supervisorMethods.push_back("    const double k_ang = 1.1;");
      cap.supervisorMethods.push_back("    const double vmax = 0.1;");
      cap.supervisorMethods.push_back("    const double wmax = 0.3;\n");

      cap.supervisorMethods.push_back("    while (rclcpp::ok())");
      cap.supervisorMethods.push_back("    {");
      cap.supervisorMethods.push_back("      if ((now() - t0).seconds() > timeout_s)");
      cap.supervisorMethods.push_back("      {");
      cap.supervisorMethods.push_back("        RCLCPP_WARN(get_logger(), \"dockWithOdom: timeout\");");
      cap.supervisorMethods.push_back("        break;");
      cap.supervisorMethods.push_back("      }\n");

      cap.supervisorMethods.push_back("      {");
      cap.supervisorMethods.push_back("        std::lock_guard<std::mutex> lock(odom_mtx_);");
      cap.supervisorMethods.push_back("        if (odom_aborting_) {");
      cap.supervisorMethods.push_back("          stopBase();");
      cap.supervisorMethods.push_back("          return;");
      cap.supervisorMethods.push_back("        }");
      cap.supervisorMethods.push_back("      }\n");

      cap.supervisorMethods.push_back("      auto od = getOdomPose();");
      cap.supervisorMethods.push_back("      if (!od)");
      cap.supervisorMethods.push_back("      {");
      cap.supervisorMethods.push_back("        rate.sleep();");
      cap.supervisorMethods.push_back("        continue;");
      cap.supervisorMethods.push_back("      }\n");
      cap.supervisorMethods.push_back("      // error in odom frame");
      cap.supervisorMethods.push_back("      double dx = target_x - od->x;");
      cap.supervisorMethods.push_back("      double dy = target_y - od->y;");
      cap.supervisorMethods.push_back("      double dist = std::hypot(dx, dy);");
      cap.supervisorMethods.push_back("      double target_heading = std::atan2(dy, dx);");
      cap.supervisorMethods.push_back("      double heading_err = target_heading - od->yaw;");
      cap.supervisorMethods.push_back("      while (heading_err > M_PI) heading_err -= 2 * M_PI;");
      cap.supervisorMethods.push_back("      while (heading_err < -M_PI) heading_err += 2 * M_PI;");
      cap.supervisorMethods.push_back("      double yaw_err = target_yaw - od->yaw;");
      cap.supervisorMethods.push_back("      while (yaw_err > M_PI) yaw_err -= 2 * M_PI;");
      cap.supervisorMethods.push_back("      while (yaw_err < -M_PI) yaw_err += 2 * M_PI;");
      cap.supervisorMethods.push_back("      RCLCPP_INFO(get_logger(), \"Dock : moving. %.2fm from goal, heading err: %.1f°, yaw err %.1f°(%.3f "
                                      "%.3f)\", dist, heading_err * 180 / M_PI, yaw_err * 180 / M_PI, od->x, od->y);");
      cap.supervisorMethods.push_back("      if (dist < 0.02 && std::abs(yaw_err) < 0.1)");
      cap.supervisorMethods.push_back("      {");
      cap.supervisorMethods.push_back("        stopBase();");
      cap.supervisorMethods.push_back("        RCLCPP_INFO(get_logger(), \"Dock: reached (%.2fm from goal, yaw err %.1f°)\", dist, yaw_err * 180 / M_PI);");
      cap.supervisorMethods.push_back(std::format("        if ({}_{})", cap.name, onReturn->name));
      cap.supervisorMethods.push_back(std::format("          {}_{}({});", cap.name, onReturn->name, argNames(onReturn->arguments)));
      cap.supervisorMethods.push_back("        return;");
      cap.supervisorMethods.push_back("      }\n");
      cap.supervisorMethods.push_back("      // Control: rotate toward target, move forward");
      cap.supervisorMethods.push_back("      geometry_msgs::msg::Twist cmd;");
      cap.supervisorMethods.push_back("      if (dist < 0.01)");
      cap.supervisorMethods.push_back("      {");
      cap.supervisorMethods.push_back("        cmd.linear.x = 0.0;");
      cap.supervisorMethods.push_back("        cmd.angular.z = clamp(k_ang * yaw_err, -wmax, wmax);");
      cap.supervisorMethods.push_back("      }");
      cap.supervisorMethods.push_back("      else");
      cap.supervisorMethods.push_back("      {");
      cap.supervisorMethods.push_back("        cmd.angular.z = clamp(k_ang * heading_err, -wmax, wmax);");
      cap.supervisorMethods.push_back("        cmd.linear.x = clamp(k_lin * dist, -vmax, vmax);");
      cap.supervisorMethods.push_back("      }");
      cap.supervisorMethods.push_back("      vel_pub_->publish(cmd);");
      cap.supervisorMethods.push_back("      rate.sleep();");
      cap.supervisorMethods.push_back("    }\n");
      cap.supervisorMethods.push_back("    stopBase();");
      cap.supervisorMethods.push_back(std::format("    if (!odom_aborting_ && {}_{})", cap.name, onError->name));
      cap.supervisorMethods.push_back(std::format("      {}_{}({});", cap.name, onError->name, argNames(onError->arguments)));
      cap.supervisorMethods.push_back("    return;");
      cap.supervisorMethods.push_back("  });");
      cap.supervisorMethods.push_back("  return Result::Success;");
      cap.supervisorMethods.push_back("}");
    }

    {
      cap.supervisorMethods.push_back(std::format("Result {}::undockWithOdom(double back_m, double timeout_s)", mOptions.supervisorClass));
      cap.supervisorMethods.push_back("{");
      cap.supervisorMethods.push_back("  auto od0 = getOdomPose();");
      cap.supervisorMethods.push_back("  if (!od0)");
      cap.supervisorMethods.push_back("  {");
      cap.supervisorMethods.push_back("    RCLCPP_ERROR(get_logger(), \"undock: no odom\");");
      cap.supervisorMethods.push_back("    return Result::Failure;");
      cap.supervisorMethods.push_back("  }\n");
      auto [threadName, content] = createThread(cap.name);
      cap.supervisorMethods.push_back(content);
      cap.supervisorMethods.push_back(std::format("  {} = std::thread([this, back_m, timeout_s, od0] {{", threadName));
      cap.supervisorMethods.push_back("    rclcpp::Rate rate(20);");
      cap.supervisorMethods.push_back("    auto t0 = now();");
      cap.supervisorMethods.push_back("    double last_x = od0->x, last_y = od0->y, traveled = 0.0;\n");
      cap.supervisorMethods.push_back("    while (rclcpp::ok())");
      cap.supervisorMethods.push_back("    {");
      cap.supervisorMethods.push_back("      if ((now() - t0).seconds() > timeout_s)");
      cap.supervisorMethods.push_back("        break;\n");

      cap.supervisorMethods.push_back("      {");
      cap.supervisorMethods.push_back("        std::lock_guard<std::mutex> lock(odom_mtx_);");
      cap.supervisorMethods.push_back("        if (odom_aborting_) {");
      cap.supervisorMethods.push_back("          stopBase();");
      cap.supervisorMethods.push_back("          return;");
      cap.supervisorMethods.push_back("        }");
      cap.supervisorMethods.push_back("      }\n");

      cap.supervisorMethods.push_back("      auto od = getOdomPose();");
      cap.supervisorMethods.push_back("      if (!od)");
      cap.supervisorMethods.push_back("      {");
      cap.supervisorMethods.push_back("        rate.sleep();");
      cap.supervisorMethods.push_back("        continue;");
      cap.supervisorMethods.push_back("      }\n");
      cap.supervisorMethods.push_back("      traveled += std::hypot(od->x - last_x, od->y - last_y);");
      cap.supervisorMethods.push_back("      last_x = od->x;");
      cap.supervisorMethods.push_back("      last_y = od->y;");
      cap.supervisorMethods.push_back("      RCLCPP_INFO(get_logger(), \"undock: backed %.2lfm of %.2lf\", traveled, back_m);");
      cap.supervisorMethods.push_back("      if (traveled >= back_m)");
      cap.supervisorMethods.push_back("      {");
      cap.supervisorMethods.push_back("        stopBase();");
      cap.supervisorMethods.push_back("        RCLCPP_INFO(get_logger(), \"undock done, traveled: %.2lfm\", traveled);");
      cap.supervisorMethods.push_back(std::format("        if ({}_{})", cap.name, onReturn->name));
      cap.supervisorMethods.push_back(std::format("          {}_{}({});", cap.name, onReturn->name, argNames(onReturn->arguments)));
      cap.supervisorMethods.push_back("        return;");
      cap.supervisorMethods.push_back("      }");
      cap.supervisorMethods.push_back("      geometry_msgs::msg::Twist cmd;");
      cap.supervisorMethods.push_back("      cmd.linear.x = -0.06;  // slow, safe");
      cap.supervisorMethods.push_back("      vel_pub_->publish(cmd);");
      cap.supervisorMethods.push_back("      rate.sleep();");
      cap.supervisorMethods.push_back("    }");
      cap.supervisorMethods.push_back("    stopBase();");
      cap.supervisorMethods.push_back(std::format("    if (!odom_aborting_ && {}_{})", cap.name, onError->name));
      cap.supervisorMethods.push_back(std::format("      {}_{}({});", cap.name, onError->name, argNames(onError->arguments)));
      cap.supervisorMethods.push_back("    return;");
      cap.supervisorMethods.push_back("  });\n");
      cap.supervisorMethods.push_back("  return Result::Success;");
      cap.supervisorMethods.push_back("}");
    }
  }
}

void RosEmitter::collectObjectDetection(Capability& cap)
{
  if (cap.actions.size() != 1)
    return;

  const auto* trigger = cap.actions.front().trigger;
  const auto* onReturn = cap.actions.front().onReturn;
  // const auto* onError = cap.actions.front().onError;
  const auto* onAbort = cap.actions.front().onAbort;

  // ======================================================================================================
  // Include dependencies
  mCmakeDeps.insert("cv_bridge");
  mCmakeDeps.insert("OpenCV");
  mCmakeDeps.insert("sensor_msgs");

  // ======================================================================================================
  // Package xml dependencies
  mPackageDeps.insert("cv_bridge");
  mPackageDeps.insert("opencv");
  mPackageDeps.insert("sensor_msgs");

  // ======================================================================================================
  // Includes - These are the necessary headers
  {
    cap.supervisorIncludes.push_back("#include <opencv2/aruco.hpp>");
    cap.supervisorIncludes.push_back("#include <opencv2/opencv.hpp>");
    cap.supervisorIncludes.push_back("#include <sensor_msgs/msg/image.hpp>");
    cap.supervisorIncludes.push_back("#include <std_msgs/msg/color_rgba.hpp>");
    cap.supervisorIncludes.push_back("#include <cv_bridge/cv_bridge.h>");
    cap.supervisorIncludes.push_back("#include <sensor_msgs/msg/camera_info.hpp>");
    cap.supervisorIncludes.push_back("#include <sensor_msgs/msg/image.hpp>");
  }
  // ======================================================================================================
  // Members - These are the members needed for this capability
  {
    cap.supervisorMembers.push_back("rclcpp::Subscription<sensor_msgs::msg::Image>::SharedPtr image_sub_;");
    cap.supervisorMembers.push_back("rclcpp::Subscription<sensor_msgs::msg::CameraInfo>::SharedPtr cam_info_sub_;");

    cap.supervisorMembers.push_back("cv::Ptr<cv::aruco::Dictionary> aruco_dict_;");
    cap.supervisorMembers.push_back("cv::Ptr<cv::aruco::DetectorParameters> detector_params_;");

    cap.supervisorMembers.push_back("std::mutex img_mtx_;");
    cap.supervisorMembers.push_back("bool img_aborting_;");
    cap.supervisorMembers.push_back("std::condition_variable img_cv_;");
    cap.supervisorMembers.push_back("sensor_msgs::msg::Image::SharedPtr last_img_;");

    cap.supervisorMembers.push_back("std::array<double, 9> K_{};");
    cap.supervisorMembers.push_back("std::vector<double> D_;");
    cap.supervisorMembers.push_back("std::string cam_optical_frame_;");
    cap.supervisorMembers.push_back("std::atomic<bool> have_cam_info_{false};");
    cap.supervisorMembers.push_back("void imageCb(const sensor_msgs::msg::Image::SharedPtr msg);");
  }
  // ======================================================================================================
  // Constructor - These are the actions necessary for the correct construction of this capability
  {
    cap.supervisorCtor.push_back("aruco_dict_ = cv::aruco::getPredefinedDictionary(cv::aruco::DICT_4X4_50);");
    cap.supervisorCtor.push_back("detector_params_ = cv::aruco::DetectorParameters::create();");
    cap.supervisorCtor.push_back("image_sub_ = create_subscription<sensor_msgs::msg::Image>(");
    cap.supervisorCtor.push_back("     get_parameter(\"camera_topic\").as_string(),");
    cap.supervisorCtor.push_back("     rclcpp::SensorDataQoS(),");
    cap.supervisorCtor.push_back(std::format("     std::bind(&{}::imageCb, this, std::placeholders::_1),", mOptions.supervisorClass));
    cap.supervisorCtor.push_back(std::format("  {});", mOptions.subscriptionOptions));
    cap.supervisorCtor.push_back("cam_info_sub_ = create_subscription<sensor_msgs::msg::CameraInfo>(");
    cap.supervisorCtor.push_back("    \"/pi_camera/camera_info\", 10,");
    cap.supervisorCtor.push_back("    [this](const sensor_msgs::msg::CameraInfo::SharedPtr msg) {");
    cap.supervisorCtor.push_back("      for (int i = 0; i < 9; ++i)");
    cap.supervisorCtor.push_back("        K_[i] = msg->k[i];");
    cap.supervisorCtor.push_back("      D_ = msg->d;");
    cap.supervisorCtor.push_back("      cam_optical_frame_ = msg->header.frame_id;  // usually ..._optical_frame");
    cap.supervisorCtor.push_back("      have_cam_info_.store(true);");
    cap.supervisorCtor.push_back("      RCLCPP_INFO_THROTTLE(get_logger(), *get_clock(), 2000, \"Got CameraInfo %s\", cam_optical_frame_.c_str());");
    cap.supervisorCtor.push_back("      auto tmp = cam_info_sub_;");
    cap.supervisorCtor.push_back("      cam_info_sub_.reset();");
    cap.supervisorCtor.push_back("    },");
    cap.supervisorCtor.push_back(std::format("    {});", mOptions.subscriptionOptions));
  }
  // ======================================================================================================
  // Parameters - These are the paramaters needed for this capability
  {
    cap.parameters.push_back("declare_parameter<std::string>(\"camera_topic\", \"/pi_camera/image_raw\");");
    cap.parameters.push_back("declare_parameter<std::string>(\"camera_frame\", \"camera_link\");");
    cap.parameters.push_back("declare_parameter<int>(\"aruco_id\", 23);");
    cap.parameters.push_back("declare_parameter<double>(\"aruco_size_m\", 0.08);");
    cap.parameters.push_back("declare_parameter<double>(\"arrival_tolerance_m\", 0.30);");
    cap.parameters.push_back("declare_parameter<double>(\"aruco_timeout_s\", 15.0);");

    cap.configParams.push_back("aruco_size_m: 0.08");
    cap.configParams.push_back("arrival_tolerance_m: 0.30");
    cap.configParams.push_back("aruco_timeout_s: 15.0");
  }
  // ======================================================================================================
  // Start - Here we add any start up actions needed by this capability

  // ======================================================================================================
  // Methods - Here we add any methods that this capability might add to the supervisor
  // Trigger
  {
    cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, trigger->name, argDecls(trigger->arguments)));
    cap.supervisorMethods.push_back("{");
    auto [threadName, content] = createThread(cap.name);
    cap.supervisorMethods.push_back(content);
    cap.supervisorMethods.push_back(std::format("  {} = std::thread([this] {{", threadName));
    cap.supervisorMethods.push_back("  const int target_id = get_parameter(\"aruco_id\").as_int();");
    cap.supervisorMethods.push_back("  const double size_m = get_parameter(\"aruco_size_m\").as_double();");
    cap.supervisorMethods.push_back("  const double tol_m = get_parameter(\"arrival_tolerance_m\").as_double();");
    cap.supervisorMethods.push_back(
      "  RCLCPP_INFO(get_logger(), \"Checking ArUco id=%d within %.2f size and %.2fm tolerance...\", target_id, size_m, tol_m);\n");

    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    std::unique_lock<std::mutex> lk(img_mtx_);");
    cap.supervisorMethods.push_back("    img_aborting_ = false;");
    cap.supervisorMethods.push_back("  }\n");

    cap.supervisorMethods.push_back("  while (true) {");
    // cap.supervisorMethods.push_back("    {");
    // cap.supervisorMethods.push_back(std::format("    std::unique_lock<std::mutex> lock({});", mOptions.abortLock));
    // cap.supervisorMethods.push_back(std::format("    if ({})", mOptions.abortFlag));
    // cap.supervisorMethods.push_back("      break;");
    // cap.supervisorMethods.push_back("    }\n");
    cap.supervisorMethods.push_back("    sensor_msgs::msg::Image::SharedPtr img;");
    cap.supervisorMethods.push_back("    {");
    cap.supervisorMethods.push_back("      std::unique_lock<std::mutex> lk(img_mtx_);");
    cap.supervisorMethods.push_back("      if (img_aborting_) break;");
    cap.supervisorMethods.push_back("      if (!img_cv_.wait_for(lk, 500ms, [&] { return last_img_ != nullptr; }))");
    cap.supervisorMethods.push_back("        continue;");
    cap.supervisorMethods.push_back("      img = last_img_;");
    cap.supervisorMethods.push_back("      last_img_.reset();  // consume");
    cap.supervisorMethods.push_back("    }\n");

    cap.supervisorMethods.push_back("    cv::Mat frame;");
    cap.supervisorMethods.push_back("    try {");
    cap.supervisorMethods.push_back("      frame = cv_bridge::toCvCopy(img, \"bgr8\")->image;");
    cap.supervisorMethods.push_back("    } catch (const std::exception& e) {");
    cap.supervisorMethods.push_back("      RCLCPP_WARN(get_logger(), \"Failed to cv_bridge::toCvCopy\");");
    cap.supervisorMethods.push_back("      continue;");
    cap.supervisorMethods.push_back("    }");
    cap.supervisorMethods.push_back("    if (frame.empty()) {\n");
    cap.supervisorMethods.push_back("      RCLCPP_WARN(get_logger(), \"Frame is empty\");");
    cap.supervisorMethods.push_back("      continue;");
    cap.supervisorMethods.push_back("    }\n");
    cap.supervisorMethods.push_back("    std::vector<int> ids;");
    cap.supervisorMethods.push_back("    std::vector<std::vector<cv::Point2f>> corners;");
    cap.supervisorMethods.push_back("    cv::aruco::detectMarkers(frame, aruco_dict_, corners, ids, detector_params_);");
    cap.supervisorMethods.push_back("    if (ids.empty()) {");
    cap.supervisorMethods.push_back("      RCLCPP_WARN(get_logger(), \"Failed to detect markers, saving image\");");
    cap.supervisorMethods.push_back("      cv::imwrite(\"/tmp/cam.png\", frame);");
    cap.supervisorMethods.push_back("      continue;");
    cap.supervisorMethods.push_back("    } else {");
    cap.supervisorMethods.push_back("      RCLCPP_INFO(get_logger(), \"Found %ld ids\", ids.size());");
    cap.supervisorMethods.push_back("      cv::Mat K = (cv::Mat_<double>(3, 3) << K_[0], K_[1], K_[2], K_[3], K_[4], K_[5], K_[6], K_[7], K_[8]);");
    cap.supervisorMethods.push_back("      cv::Mat D(D_);");
    cap.supervisorMethods.push_back("      std::vector<cv::Vec3d> rvecs, tvecs;");
    cap.supervisorMethods.push_back("      cv::aruco::estimatePoseSingleMarkers(corners, size_m, K, D, rvecs, tvecs);");
    cap.supervisorMethods.push_back("      for (size_t i = 0; i < ids.size(); ++i)");
    cap.supervisorMethods.push_back("      {");
    cap.supervisorMethods.push_back("        if (ids[i] != target_id) continue;");
    cap.supervisorMethods.push_back("        cv::Mat Rcv;");
    cap.supervisorMethods.push_back("        cv::Rodrigues(rvecs[i], Rcv);  // 3x3 rotation matrix");
    cap.supervisorMethods.push_back("        tf2::Matrix3x3 R(");
    cap.supervisorMethods.push_back("            Rcv.at<double>(0, 0), Rcv.at<double>(0, 1), Rcv.at<double>(0, 2),");
    cap.supervisorMethods.push_back("            Rcv.at<double>(1, 0), Rcv.at<double>(1, 1), Rcv.at<double>(1, 2),");
    cap.supervisorMethods.push_back("            Rcv.at<double>(2, 0), Rcv.at<double>(2, 1), Rcv.at<double>(2, 2));");
    cap.supervisorMethods.push_back("        tf2::Quaternion q;");
    cap.supervisorMethods.push_back("        R.getRotation(q);");
    cap.supervisorMethods.push_back("        geometry_msgs::msg::PoseStamped pose;");
    cap.supervisorMethods.push_back("        pose.header.stamp = now();");
    cap.supervisorMethods.push_back("        pose.header.frame_id = \"camera_rgb_optical_frame\";");
    cap.supervisorMethods.push_back("        pose.pose.position.x = tvecs[i][0];");
    cap.supervisorMethods.push_back("        pose.pose.position.y = tvecs[i][1];");
    cap.supervisorMethods.push_back("        pose.pose.position.z = tvecs[i][2];");
    cap.supervisorMethods.push_back("        pose.pose.orientation = tf2::toMsg(q.normalize());");
    cap.supervisorMethods.push_back("        RCLCPP_ERROR(get_logger(), \"Found ArUco (%s) %.2f %.2f %.2f\", cam_optical_frame_.c_str(),"
                                    "pose.pose.position.x, pose.pose.position.y, pose.pose.position.z);\n");
    cap.supervisorMethods.push_back(std::format("        if ({}_{})", cap.name, onReturn->name));
    cap.supervisorMethods.push_back(std::format("          {}_{}({});", cap.name, onReturn->name, argNames(onReturn->arguments)));
    cap.supervisorMethods.push_back("        break;");
    cap.supervisorMethods.push_back("        }");
    cap.supervisorMethods.push_back("        return;");
    cap.supervisorMethods.push_back("      }");
    cap.supervisorMethods.push_back("    }");
    cap.supervisorMethods.push_back("  });");
    cap.supervisorMethods.push_back("  return Result::Success;");
    cap.supervisorMethods.push_back("}");
  }

  // Abort
  {
    cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, onAbort->name, argDecls(onAbort->arguments)));
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    std::unique_lock<std::mutex> lk(img_mtx_);");
    cap.supervisorMethods.push_back("    img_aborting_ = true;");
    cap.supervisorMethods.push_back("  }\n");

    cap.supervisorMethods.push_back("  return Result::Success;");
    cap.supervisorMethods.push_back("}");
  }

  cap.supervisorMethods.push_back(std::format("void {}::imageCb(const sensor_msgs::msg::Image::SharedPtr msg)", mOptions.supervisorClass));
  cap.supervisorMethods.push_back("{");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    std::unique_lock<std::mutex> lk(img_mtx_);");
  cap.supervisorMethods.push_back("    last_img_ = msg;");
  cap.supervisorMethods.push_back("  }");
  cap.supervisorMethods.push_back("  img_cv_.notify_all();");
  cap.supervisorMethods.push_back("}");
}

void RosEmitter::collectGrip(Capability& cap)
{
  mCmakeDeps.insert("moveit_ros_planning_interface");
  mCmakeDeps.insert("tf2_geometry_msgs");

  // ======================================================================================================
  // Package xml dependencies
  mPackageDeps.insert("moveit_ros_planning_interface");
  mPackageDeps.insert("tf2_geometry_msgs");

  // ======================================================================================================
  // Includes - These are the necessary headers

  cap.supervisorIncludes.push_back("#include <moveit/move_group_interface/move_group_interface.h>");
  cap.supervisorIncludes.push_back("#include <tf2_geometry_msgs/tf2_geometry_msgs.hpp>");

  // ======================================================================================================
  // Members - These are the members needed for this capability

  cap.supervisorMembers.push_back("std::mutex grip_mtx_;");
  cap.supervisorMembers.push_back("bool grip_aborted_{false};");
  cap.supervisorMembers.push_back("bool grip_aborting_{false};");
  cap.supervisorMembers.push_back("std::condition_variable grip_cv_;");
  cap.supervisorMembers.push_back("std::shared_ptr<moveit::planning_interface::MoveGroupInterface> arm_mgi_;");
  cap.supervisorMembers.push_back("std::shared_ptr<moveit::planning_interface::MoveGroupInterface> gripper_mgi_;");
  cap.supervisorMembers.push_back("bool moveGripperHome();\n");
  cap.supervisorMembers.push_back("bool grip_cancelled();");
  cap.supervisorMembers.push_back("void grip_cancel_done();");
  cap.supervisorMembers.push_back("geometry_msgs::msg::PoseStamped applyToolOffset(const geometry_msgs::msg::PoseStamped& at_marker);\n");

  // ======================================================================================================
  // Constructor - These are the actions necessary for the correct construction of this capability

  // ======================================================================================================
  // Parameters - These are the paramaters needed for this capability

  cap.parameters.push_back("declare_parameter<std::vector<double>>(\"target_offset_xyz\", {0.18, 0.0, 0.2});");
  cap.parameters.push_back("declare_parameter<std::vector<double>>(\"target_offset_rpy\", {0.0, 0.0, 0.03});");
  cap.parameters.push_back("declare_parameter<std::vector<double>>(\"drive_pose\", {-0.068, 0.0, 0.26});");
  cap.parameters.push_back("declare_parameter<std::string>(\"arm_group\", \"arm\");");
  cap.parameters.push_back("declare_parameter<std::string>(\"eef_link\", \"end_effector_link\");\n");

  cap.configParams.push_back("arm_group: \"arm\"");
  cap.configParams.push_back("eef_link: \"end_effector_link\"");
  cap.configParams.push_back("drive_pose: [-0.068, 0.0, 0.26]");
  cap.configParams.push_back("target_offset_xyz: [0.2, 0.0, 0.15]");
  cap.configParams.push_back("target_offset_rpy: [0.0, 0.0, 0.2]");

  // ======================================================================================================
  // Start - Here we add any start up actions needed by this capability
  cap.supervisorStart.push_back("if (arm_mgi_ == nullptr){ ");
  cap.supervisorStart.push_back(
    "  arm_mgi_ = std::make_shared<moveit::planning_interface::MoveGroupInterface>(shared_from_this(), get_parameter(\"arm_group\").as_string());");
  cap.supervisorStart.push_back("  arm_mgi_->setEndEffectorLink(get_parameter(\"eef_link\").as_string());");
  cap.supervisorStart.push_back("}");
  cap.supervisorStart.push_back("if (gripper_mgi_ == nullptr){ ");
  cap.supervisorStart.push_back("  gripper_mgi_ = std::make_shared<moveit::planning_interface::MoveGroupInterface>(shared_from_this(), \"gripper\");");
  cap.supervisorStart.push_back("}");
  cap.supervisorStart.push_back("if (!moveGripperHome()) {");
  cap.supervisorStart.push_back("  RCLCPP_ERROR(get_logger(), \"Failed to set arm to drive position.\");");
  cap.supervisorStart.push_back("  rclcpp::shutdown();");
  cap.supervisorStart.push_back("  return;");
  cap.supervisorStart.push_back("}");

  cap.supervisorMethods.push_back(
    std::format("geometry_msgs::msg::PoseStamped {}::applyToolOffset(const geometry_msgs::msg::PoseStamped& at_marker)", mOptions.supervisorClass));
  cap.supervisorMethods.push_back("{");
  cap.supervisorMethods.push_back("  auto offs_xyz = get_parameter(\"target_offset_xyz\").as_double_array();");
  cap.supervisorMethods.push_back("  auto offs_rpy = get_parameter(\"target_offset_rpy\").as_double_array();\n");
  cap.supervisorMethods.push_back("  RCLCPP_INFO(get_logger(),");
  cap.supervisorMethods.push_back("              \"Position before (%s) p=(%.3f, %.3f, %.3f) q=(%.3f, %.3f, %.3f, %.3f)\",");
  cap.supervisorMethods.push_back("              at_marker.header.frame_id.c_str(),");
  cap.supervisorMethods.push_back("              at_marker.pose.position.x, at_marker.pose.position.y, at_marker.pose.position.z,");
  cap.supervisorMethods.push_back(
    "              at_marker.pose.orientation.x, at_marker.pose.orientation.y, at_marker.pose.orientation.z, at_marker.pose.orientation.w);\n");
  cap.supervisorMethods.push_back("  geometry_msgs::msg::PoseStamped tgt = at_marker;  // same frame_id (base_footprint)");
  cap.supervisorMethods.push_back("  // 1) Position offset in base_footprint (world) axes");
  cap.supervisorMethods.push_back("  tgt.pose.position.x = offs_xyz[0];");
  cap.supervisorMethods.push_back("  tgt.pose.position.y = offs_xyz[1];");
  cap.supervisorMethods.push_back("  tgt.pose.position.z = offs_xyz[2];");
  cap.supervisorMethods.push_back("  // 2) Orientation offset relative to world (optional)");
  cap.supervisorMethods.push_back("  tf2::Quaternion q_world_offset;");
  cap.supervisorMethods.push_back("  q_world_offset.setRPY(offs_rpy[0], offs_rpy[1], offs_rpy[2]);  // radians");
  cap.supervisorMethods.push_back("  tf2::Quaternion q_marker_world;");
  cap.supervisorMethods.push_back("  tf2::fromMsg(at_marker.pose.orientation, q_marker_world);");
  cap.supervisorMethods.push_back("  // If you want to keep the same orientation but add a world-frame tweak, pre-multiply:");
  cap.supervisorMethods.push_back("  tf2::Quaternion q_target_world = q_world_offset * q_marker_world;");
  cap.supervisorMethods.push_back("  q_target_world.normalize();");
  cap.supervisorMethods.push_back("  tgt.pose.orientation = tf2::toMsg(q_world_offset);");
  cap.supervisorMethods.push_back("  return tgt;");
  cap.supervisorMethods.push_back("}");

  cap.supervisorMethods.push_back(std::format("bool {}::moveGripperHome()", mOptions.supervisorClass));
  cap.supervisorMethods.push_back("{");
  cap.supervisorMethods.push_back("  if (!arm_mgi_)");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    RCLCPP_WARN(get_logger(), \"No arm mgi\");");
  cap.supervisorMethods.push_back("    return false;");
  cap.supervisorMethods.push_back("  }\n");
  cap.supervisorMethods.push_back("  auto drive_pose = get_parameter(\"drive_pose\").as_double_array();\n");
  cap.supervisorMethods.push_back("  const auto planning_frame = arm_mgi_->getPlanningFrame();");
  cap.supervisorMethods.push_back("  arm_mgi_->setPoseReferenceFrame(planning_frame);");
  cap.supervisorMethods.push_back("  arm_mgi_->setStartStateToCurrentState();");
  cap.supervisorMethods.push_back("  arm_mgi_->clearPoseTargets();");
  cap.supervisorMethods.push_back("  arm_mgi_->setGoalTolerance(0.01);             // 1 cm");
  cap.supervisorMethods.push_back("  arm_mgi_->setGoalOrientationTolerance(0.25);  // ~20°");
  cap.supervisorMethods.push_back("  arm_mgi_->setPlanningTime(10.0);");
  cap.supervisorMethods.push_back("  arm_mgi_->setNumPlanningAttempts(10);\n");
  cap.supervisorMethods.push_back("  arm_mgi_->setPositionTarget(drive_pose[0], drive_pose[1], drive_pose[2], arm_mgi_->getEndEffectorLink());\n");
  cap.supervisorMethods.push_back("  moveit::planning_interface::MoveGroupInterface::Plan plan;");
  cap.supervisorMethods.push_back("  auto planResult = arm_mgi_->plan(plan);");
  cap.supervisorMethods.push_back("    if (grip_cancelled())");
  cap.supervisorMethods.push_back("    {");
  cap.supervisorMethods.push_back("      RCLCPP_INFO(get_logger(), \"Grip operation cancelled while planning homing\");");
  if (cap.actions.size() == 1)
    cap.supervisorMethods.push_back("      grip_cancel_done();");

  cap.supervisorMethods.push_back("      return false;");
  cap.supervisorMethods.push_back("    }\n");

  cap.supervisorMethods.push_back("  if (planResult != moveit::core::MoveItErrorCode::SUCCESS) {");
  cap.supervisorMethods.push_back("    RCLCPP_ERROR(get_logger(), \"MoveIt plan to home failed.\");");
  cap.supervisorMethods.push_back("    return false;");
  cap.supervisorMethods.push_back("  }\n");

  cap.supervisorMethods.push_back("  auto executionResult = arm_mgi_->execute(plan);");
  cap.supervisorMethods.push_back("    if (grip_cancelled())");
  cap.supervisorMethods.push_back("    {");
  cap.supervisorMethods.push_back("      RCLCPP_INFO(get_logger(), \"Grip operation cancelled while homing\");");
  if (cap.actions.size() == 1)
    cap.supervisorMethods.push_back("      grip_cancel_done();");

  cap.supervisorMethods.push_back("      return false;");
  cap.supervisorMethods.push_back("    }\n");

  cap.supervisorMethods.push_back("  if (executionResult != moveit::core::MoveItErrorCode::SUCCESS)");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    RCLCPP_ERROR(get_logger(), \"MoveIt exec failed.\");");
  cap.supervisorMethods.push_back("    return false;");
  cap.supervisorMethods.push_back("  }\n");
  cap.supervisorMethods.push_back("  return true;");
  cap.supervisorMethods.push_back("}\n");

  cap.launchNodes.push_back("move_group");
  cap.launchDescriptions.push_back("move_group = IncludeLaunchDescription(");
  cap.launchDescriptions.push_back("        PythonLaunchDescriptionSource(");
  cap.launchDescriptions.push_back("            PathJoinSubstitution([");
  cap.launchDescriptions.push_back("                FindPackageShare('turtlebot3_manipulation_moveit_config'),");
  cap.launchDescriptions.push_back("                'launch',");
  cap.launchDescriptions.push_back("                'move_group.launch.py',");
  cap.launchDescriptions.push_back("            ])");
  cap.launchDescriptions.push_back("        )");
  cap.launchDescriptions.push_back("    )");

  cap.supervisorMethods.push_back(std::format("bool {}::grip_cancelled()", mOptions.supervisorClass));
  cap.supervisorMethods.push_back("{");
  cap.supervisorMethods.push_back("  std::lock_guard<std::mutex> lock(grip_mtx_);");
  cap.supervisorMethods.push_back("  return grip_aborting_;");
  cap.supervisorMethods.push_back("}");

  cap.supervisorMethods.push_back(std::format("void {}::grip_cancel_done()", mOptions.supervisorClass));
  cap.supervisorMethods.push_back("{");
  cap.supervisorMethods.push_back("  {");
  cap.supervisorMethods.push_back("    std::lock_guard<std::mutex> lock(grip_mtx_);");
  cap.supervisorMethods.push_back("    grip_aborted_ = true;");
  cap.supervisorMethods.push_back("  }");
  cap.supervisorMethods.push_back("  grip_cv_.notify_all();");
  cap.supervisorMethods.push_back("}");

  if (cap.actions.size() != 1)
    return;

  const auto* trigger = cap.actions.front().trigger;
  const auto* onReturn = cap.actions.front().onReturn;
  const auto* onError = cap.actions.front().onError;
  const auto* onAbort = cap.actions.front().onAbort;

  // ======================================================================================================
  // Methods - Here we add any methods that this capability might add to the supervisor
  // Trigger
  {
    cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, trigger->name, argDecls(trigger->arguments)));
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    std::lock_guard<std::mutex> lock(grip_mtx_);");
    cap.supervisorMethods.push_back("    grip_aborting_ = false;");
    cap.supervisorMethods.push_back("    grip_aborted_ = false;");
    cap.supervisorMethods.push_back("  }\n");
    auto [threadName, content] = createThread(cap.name);
    cap.supervisorMethods.push_back(content);
    cap.supervisorMethods.push_back(std::format("  {} = std::thread([this, pose, grip] {{", threadName));
    cap.supervisorMethods.push_back("    auto goal = applyToolOffset(pose);");
    cap.supervisorMethods.push_back("    const auto planning_frame = arm_mgi_->getPlanningFrame();");
    cap.supervisorMethods.push_back("    arm_mgi_->setPoseReferenceFrame(planning_frame);");
    cap.supervisorMethods.push_back("    arm_mgi_->setStartStateToCurrentState();");
    cap.supervisorMethods.push_back("    arm_mgi_->clearPoseTargets();");
    cap.supervisorMethods.push_back("    arm_mgi_->setGoalTolerance(0.01);");
    cap.supervisorMethods.push_back("    arm_mgi_->setGoalOrientationTolerance(0.25);");
    cap.supervisorMethods.push_back("    arm_mgi_->setPlanningTime(10.0);");
    cap.supervisorMethods.push_back("    arm_mgi_->setNumPlanningAttempts(10);\n");
    cap.supervisorMethods.push_back(
      "    arm_mgi_->setPositionTarget(goal.pose.position.x, goal.pose.position.y, goal.pose.position.z, arm_mgi_->getEndEffectorLink());\n");
    cap.supervisorMethods.push_back("    moveit::planning_interface::MoveGroupInterface::Plan plan;");

    cap.supervisorMethods.push_back("    auto planResult = arm_mgi_->plan(plan);");
    cap.supervisorMethods.push_back("    if (grip_cancelled())");
    cap.supervisorMethods.push_back("    {");
    cap.supervisorMethods.push_back("      RCLCPP_INFO(get_logger(), \"Grip operation cancelled while planning\");");
    cap.supervisorMethods.push_back("      grip_cancel_done();");
    cap.supervisorMethods.push_back("      return;");
    cap.supervisorMethods.push_back("    }");

    cap.supervisorMethods.push_back("    if (planResult != moveit::core::MoveItErrorCode::SUCCESS) {");
    cap.supervisorMethods.push_back("      RCLCPP_ERROR(get_logger(), \"MoveIt plan failed.\");");
    cap.supervisorMethods.push_back(std::format("      if ({}_{})", cap.name, onError->name));
    cap.supervisorMethods.push_back(std::format("        {}_{}();", cap.name, onError->name, argNames(onError->arguments)));
    cap.supervisorMethods.push_back("      return;");
    cap.supervisorMethods.push_back("    }\n");

    cap.supervisorMethods.push_back("    auto executionResult = arm_mgi_->execute(plan);");
    cap.supervisorMethods.push_back("    if (grip_cancelled())");
    cap.supervisorMethods.push_back("    {");
    cap.supervisorMethods.push_back("      RCLCPP_INFO(get_logger(), \"Grip operation cancelled while executing\");");
    cap.supervisorMethods.push_back("      grip_cancel_done();");
    cap.supervisorMethods.push_back("      return;");
    cap.supervisorMethods.push_back("    }\n");

    cap.supervisorMethods.push_back("    if (executionResult != moveit::core::MoveItErrorCode::SUCCESS) {");
    cap.supervisorMethods.push_back("      RCLCPP_ERROR(get_logger(), \"MoveIt exec failed.\");");
    cap.supervisorMethods.push_back(std::format("      if ({}_{})", cap.name, onError->name));
    cap.supervisorMethods.push_back(std::format("        {}_{}();", cap.name, onError->name, argNames(onError->arguments)));
    cap.supervisorMethods.push_back("      return;");
    cap.supervisorMethods.push_back("    }\n");
    // TODO: Do we really need this?
    cap.supervisorMethods.push_back("    rclcpp::sleep_for(std::chrono::seconds(1));\n");
    cap.supervisorMethods.push_back("    if (gripper_mgi_) {");
    cap.supervisorMethods.push_back("      gripper_mgi_->setNamedTarget(grip ? \"close\" : \"open\");");
    cap.supervisorMethods.push_back("      gripper_mgi_->move();");
    cap.supervisorMethods.push_back("    }\n");
    cap.supervisorMethods.push_back("    if (!moveGripperHome())");
    cap.supervisorMethods.push_back("    {");
    cap.supervisorMethods.push_back("      RCLCPP_ERROR(get_logger(), \"Failed to set arm to drive position.\");");
    cap.supervisorMethods.push_back(std::format("      if (!grip_cancelled() && {}_{})", cap.name, onError->name));
    cap.supervisorMethods.push_back(std::format("        {}_{}();", cap.name, onError->name, argNames(onError->arguments)));
    cap.supervisorMethods.push_back("      return;");
    cap.supervisorMethods.push_back("    }\n");
    cap.supervisorMethods.push_back(std::format("    if ({}_{})", cap.name, onReturn->name));
    cap.supervisorMethods.push_back(std::format("      {}_{}();", cap.name, onReturn->name, argNames(onReturn->arguments)));
    cap.supervisorMethods.push_back("  });");
    cap.supervisorMethods.push_back("  return Result::Success;");
    cap.supervisorMethods.push_back("}\n");
  }

  // Abort
  {
    cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, onAbort->name, argDecls(onAbort->arguments)));
    cap.supervisorMethods.push_back("{");
    cap.supervisorMethods.push_back("  // We use the standard abort");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    std::lock_guard<std::mutex> lock(grip_mtx_);");
    cap.supervisorMethods.push_back("    grip_aborting_ = true;");
    cap.supervisorMethods.push_back("    grip_aborted_ = false; // Ensure it needs to be updated");
    cap.supervisorMethods.push_back("  }\n");

    cap.supervisorMethods.push_back("  if (arm_mgi_) arm_mgi_->stop();");
    cap.supervisorMethods.push_back("  if (gripper_mgi_) gripper_mgi_->stop();\n");

    cap.supervisorMethods.push_back("  std::unique_lock lock(grip_mtx_);");
    cap.supervisorMethods.push_back("  const bool finished = grip_cv_.wait_for(lock, std::chrono::seconds(5), [this] { return grip_aborted_; });");
    cap.supervisorMethods.push_back("  if (!finished)");
    cap.supervisorMethods.push_back("  {");
    cap.supervisorMethods.push_back("    RCLCPP_ERROR(get_logger(), \"Timed out waiting for canceled handling to finish\");");
    cap.supervisorMethods.push_back("    return Result::Failure;");
    cap.supervisorMethods.push_back("  }\n");

    cap.supervisorMethods.push_back("  return Result::Success;");
    cap.supervisorMethods.push_back("}\n");
  }
}

void RosEmitter::collectBatteryMonitor(Capability& cap)
{
  if (cap.actions.size() != 2)
    return;

  mCmakeDeps.insert("sensor_msgs");

  // ======================================================================================================
  // Package xml dependencies
  mPackageDeps.insert("sensor_msgs");

  // ======================================================================================================
  // Includes - These are the necessary headers

  cap.supervisorIncludes.push_back("#include <sensor_msgs/msg/battery_state.hpp>");
  cap.supervisorIncludes.push_back("#include <std_msgs/msg/bool.hpp>");
  cap.supervisorIncludes.push_back("#include <geometry_msgs/msg/pose_stamped.hpp>");

  // ======================================================================================================
  // Members - These are the members needed for this capability

  cap.supervisorMembers.push_back("rclcpp::Subscription<sensor_msgs::msg::BatteryState>::SharedPtr battery_sub_;");
  cap.supervisorMembers.push_back("rclcpp::Subscription<sensor_msgs::msg::BatteryState>::SharedPtr charging_sub_;");
  cap.supervisorMembers.push_back("rclcpp::Publisher<std_msgs::msg::Bool>::SharedPtr charging_pub_;");
  cap.supervisorMembers.push_back("bool low_{false};");
  cap.supervisorMembers.push_back("bool charging_{false};");

  // ======================================================================================================
  // Constructor - These are the actions necessary for the correct construction of this capability

  // ======================================================================================================
  // Parameters - These are the paramaters needed for this capability

  // ======================================================================================================
  // Constructor - These are the actions necessary for the correct construction of this capability

  cap.supervisorCtor.push_back("charging_pub_ = create_publisher<std_msgs::msg::Bool>(\"/battery/charging_cmd\", 10);");

  for (const auto& action : cap.actions)
  {
    const auto* trigger = action.trigger;
    const auto* onReturn = action.onReturn;
    // const auto* onError = action.onError;
    const auto* onAbort = action.onAbort;

    if (trigger && trigger->name == "monitor")
    {
      if (trigger->arguments.size() != 1)
        return;

      auto thresholdName = trigger->arguments.at(0).name;

      // Trigger
      cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, trigger->name, argDecls(trigger->arguments)));
      cap.supervisorMethods.push_back("{");
      cap.supervisorMethods.push_back("  if (battery_sub_)\n"
                                      "    return Result::Success;\n");
      cap.supervisorMethods.push_back(
        std::format("  battery_sub_ = create_subscription<sensor_msgs::msg::BatteryState>(\n"
                    "        \"/battery/state\", rclcpp::SensorDataQoS(), [this, {}](sensor_msgs::msg::BatteryState::SharedPtr msg) {{\n"
                    "          if (!std::isfinite(msg->percentage) || msg->percentage < 0.0) return;\n"
                    "          bool next = low_;\n"
                    "          if (!low_ && msg->percentage <= {}) next = true;\n"
                    "          if (low_ && msg->percentage >= {} + 0.05) next = false;\n"
                    "          if (next != low_) {{\n"
                    "            RCLCPP_INFO(get_logger(), \"Battery low? %d %d\", low_, next);\n"
                    "            low_ = next;\n"
                    "            if (low_ && {}_{})\n"
                    "               {}_{}();\n"
                    "          }}\n"
                    "          RCLCPP_INFO(get_logger(), \" Battery %.1f%% -> %s \", msg->percentage * 100.0, low_ ? \" LOW \" : \" OK \");\n"
                    "        }});",
                    thresholdName, thresholdName, thresholdName, cap.name, onReturn->name, cap.name, onReturn->name));
      cap.supervisorMethods.push_back("  return Result::Success;");
      cap.supervisorMethods.push_back("}\n");

      // Abort
      if (onAbort)
      {
        cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, onAbort->name, argDecls(onAbort->arguments)));
        cap.supervisorMethods.push_back("{");
        cap.supervisorMethods.push_back("  battery_sub_.reset();");
        cap.supervisorMethods.push_back("  low_ = false;");
        cap.supervisorMethods.push_back("  return Result::Success;");
        cap.supervisorMethods.push_back("}\n");
      }
    }
    else if (trigger && trigger->name == "charge")
    {
      // Trigger
      cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, trigger->name, argDecls(trigger->arguments)));
      cap.supervisorMethods.push_back("{");
      cap.supervisorMethods.push_back("  if (!charging_sub_)");
      cap.supervisorMethods.push_back("  {");
      cap.supervisorMethods.push_back(
        std::format("    charging_sub_ = create_subscription<sensor_msgs::msg::BatteryState>(\n"
                    "          \"/battery/state\", rclcpp::SensorDataQoS(), [this](sensor_msgs::msg::BatteryState::SharedPtr msg) {{\n"
                    "            if (!std::isfinite(msg->percentage) || msg->percentage < 0.0) return;\n"
                    "            if (!charging_) return;\n"
                    "            if (msg->percentage >= 0.4 && {}_{})\n"
                    "            {{"
                    "              charging_ = false;"
                    "              {}_{}();\n"
                    "              auto tmp = charging_sub_;\n"
                    "              charging_sub_.reset();\n"
                    "            }}"
                    "            RCLCPP_INFO(get_logger(), \" Battery during charge: %.1f%%\", msg->percentage * 100.0);\n"
                    "          }});",
                    cap.name, onReturn->name, cap.name, onReturn->name));
      cap.supervisorMethods.push_back("  }");
      cap.supervisorMethods.push_back("  double dx = (charger_pose.pose.position.x - pose.pose.position.x);");
      cap.supervisorMethods.push_back("  double dy = (charger_pose.pose.position.y - pose.pose.position.y);");
      cap.supervisorMethods.push_back("  double distance = (dx * dx) + (dy * dy);");
      cap.supervisorMethods.push_back("  RCLCPP_INFO(get_logger(), \"Distance to charger: %.2lf > 1\", distance);");
      cap.supervisorMethods.push_back("  if (distance > 1)");
      cap.supervisorMethods.push_back("    return Result::Failure;\n");
      cap.supervisorMethods.push_back("  std_msgs::msg::Bool msg;");
      cap.supervisorMethods.push_back("  msg.data = true;");
      cap.supervisorMethods.push_back("  charging_pub_->publish(msg);");
      cap.supervisorMethods.push_back("  charging_ = true;");
      cap.supervisorMethods.push_back("  return Result::Success;");
      cap.supervisorMethods.push_back("}\n");

      // Abort
      if (onAbort)
      {
        cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, onAbort->name, argDecls(onAbort->arguments)));
        cap.supervisorMethods.push_back("{");
        cap.supervisorMethods.push_back("  charging_sub_.reset();");
        cap.supervisorMethods.push_back("  std_msgs::msg::Bool msg;");
        cap.supervisorMethods.push_back("  msg.data = false;");
        cap.supervisorMethods.push_back("  charging_pub_->publish(msg);");
        cap.supervisorMethods.push_back("  charging_ = false;");
        cap.supervisorMethods.push_back("  return Result::Success;");
        cap.supervisorMethods.push_back("}");
      }
    }
  }
}

VoidResult RosEmitter::collectGasDetector(Capability& cap)
{
  mCmakeDeps.insert("std_msgs");
  mPackageDeps.insert("std_msgs");

  cap.supervisorIncludes.push_back("#include <std_msgs/msg/float64.hpp>");
  cap.supervisorIncludes.push_back("#include <atomic>");
  cap.supervisorIncludes.push_back("#include <chrono>");
  cap.supervisorIncludes.push_back("#include <cmath>");
  cap.supervisorIncludes.push_back("#include <cstdint>");
  cap.supervisorIncludes.push_back("#include <exception>");

  cap.supervisorMembers.push_back("std::mutex gas_mutex_;");
  cap.supervisorMembers.push_back("rclcpp::Subscription<std_msgs::msg::Float64>::SharedPtr gas_sub_;");

  // const auto topic = cap.route.empty() ? "/gas_sensor/concentration" : cap.route;
  const std::string topic = "/gas_sensor/concentration";
  if (topic.find_first_of("\"\\\r\n") != std::string::npos)
    return VoidResult::Failed("GasDetector: invalid topic");

  cap.parameters.push_back(std::format("declare_parameter<std::string>(\"{}.topic\", \"{}\");", cap.name, topic));
  cap.parameters.push_back(std::format("declare_parameter<double>(\"{}.sample_timeout\", 2.0);", cap.name));

  // Only collect actions actually used by the mission: the IR may contain
  // either Measure, DetectLeak, or both. The capability is single-operation.
  if (cap.actions.size() != 1)
    return VoidResult();

  const auto* trigger = cap.actions.front().trigger;
  const auto* onReturn = cap.actions.front().onReturn;
  const auto* onError = cap.actions.front().onError;
  const auto* onAbort = cap.actions.front().onAbort;

  cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, trigger->name, argDecls(trigger->arguments)));
  cap.supervisorMethods.push_back("{\n");
  cap.supervisorMethods.push_back("  if (gas_sub_)");
  cap.supervisorMethods.push_back("    return Result::Failure;\n");
  cap.supervisorMethods.push_back(
    "  gas_sub_ = create_subscription<std_msgs::msg::Float64>(\"/gas_sensor/concentration\", rclcpp::SensorDataQoS(),\n"
    "                                                         [this, lessThan, threshold](std_msgs::msg::Float64::SharedPtr msg) {\n"
    "                                                           RCLCPP_INFO(get_logger(), \"Gas concentration %.4lf vs %.4lf\", msg->data, threshold);\n"
    "                                                           if ((!lessThan && msg->data >= threshold) || (lessThan && msg->data < threshold))\n"
    "                                                           {\n"
    "                                                             auto tmp = gas_sub_;\n"
    "                                                             gas_sub_.reset();\n");
  cap.supervisorMethods.push_back(std::format("                                                             if ({}_{})", cap.name, onReturn->name));
  cap.supervisorMethods.push_back(std::format("                                                               {}_{}(msg->data);", cap.name, onReturn->name));
  cap.supervisorMethods.push_back("                                                           }");
  cap.supervisorMethods.push_back("                                                         });");
  cap.supervisorMethods.push_back("  return Result::Success;");
  cap.supervisorMethods.push_back("}\n");

  cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, onAbort->name, argDecls(onAbort->arguments)));
  cap.supervisorMethods.push_back("{");
  cap.supervisorMethods.push_back("  std::lock_guard<std::mutex> lock(gas_mutex_);");
  cap.supervisorMethods.push_back("  gas_sub_.reset();");
  cap.supervisorMethods.push_back("  return Result::Success;");
  cap.supervisorMethods.push_back("}\n");

  return VoidResult();
}

void RosEmitter::collectSiren(Capability& cap)
{
  if (cap.actions.empty())
    return;

  mCmakeDeps.insert("std_srvs");
  mPackageDeps.insert("std_srvs");
  mPackageDeps.insert("maki_siren");

  cap.launchIncludes.insert("from launch_ros.actions import Node");

  cap.launchDescriptions.push_back("siren = Node(");
  cap.launchDescriptions.push_back("    package='maki_siren',");
  cap.launchDescriptions.push_back("    executable='siren',");
  cap.launchDescriptions.push_back("    name='siren',");
  cap.launchDescriptions.push_back("    output='screen',");
  cap.launchDescriptions.push_back("    emulate_tty=True,");
  cap.launchDescriptions.push_back(")");

  cap.launchNodes.push_back("siren");

  cap.supervisorIncludes.push_back("#include <std_srvs/srv/set_bool.hpp>");
  cap.supervisorIncludes.push_back("#include <chrono>");
  cap.supervisorIncludes.push_back("#include <future>");

  cap.supervisorMembers.push_back("rclcpp::Client<std_srvs::srv::SetBool>::SharedPtr siren_client_;");
  cap.supervisorMembers.push_back("Result setSiren(bool enable);");

  cap.supervisorCtor.push_back(
    std::format("siren_client_ = create_client<std_srvs::srv::SetBool>(\"/siren\", rmw_qos_profile_services_default, {});", mOptions.callbackGroup));

  cap.supervisorMethods.push_back(std::format("Result {}::setSiren(bool enable)", mOptions.supervisorClass));
  cap.supervisorMethods.push_back("{");
  cap.supervisorMethods.push_back("  if (!siren_client_->wait_for_service(std::chrono::seconds(1)))"
                                  "    return Result::Failure;\n"
                                  "  auto request = std::make_shared<std_srvs::srv::SetBool::Request>();\n"
                                  "  request->data = enable;\n"
                                  "  auto future = siren_client_->async_send_request(request);\n"
                                  "  if (future.wait_for(std::chrono::seconds(2)) != std::future_status::ready)\n"
                                  "  {\n"
                                  "    siren_client_->remove_pending_request(future);\n"
                                  "    return Result::Failure;\n"
                                  "  }\n"
                                  "  return Result::Done;");
  cap.supervisorMethods.push_back("}\n");

  if (cap.actions.size() != 2)
    return;

  for (const auto& action : cap.actions)
  {
    const auto* trigger = action.trigger;
    if (!trigger)
      continue;

    cap.supervisorMethods.push_back(std::format("Result {}::{}{}({})", mOptions.supervisorClass, cap.name, trigger->name, argDecls(trigger->arguments)));
    cap.supervisorMethods.push_back("{");
    if (trigger->name == "start_siren")
      cap.supervisorMethods.push_back("  return setSiren(true);");
    else
      cap.supervisorMethods.push_back("  return setSiren(false);");
    cap.supervisorMethods.push_back("}");
  }
}

// -----------------------------------------------------------------------------
// Support-file emitters
//
// Keep the existing emitCMakeLists / emitPackageXml / emitMainCpp /
// emitLaunchPy / emitExtraLaunchPy / emitParamsYaml implementations from the
// previous RosEmitter. Their behavior is independent of AST vs IR.
//
// The only required change in emitMainCpp is that the generated capability
// adapter names now come from cap.name/cap.className exactly as above.
// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
// Capability-specific generators
//
// Move the existing collectDrive, collectObjectDetection, collectApproach and
// collectGrip bodies here unchanged first. Their generated ROS behavior remains
// intentionally capability-specific.
//
// Mechanical changes inside those methods:
//   old cap.trigger->args   -> cap.trigger->arguments
//   old cap.onReturn->args  -> cap.onReturn->arguments
//   old cap.onError->args   -> cap.onError->arguments
//   old cap.onAbort->args   -> cap.onAbort->arguments
//
// argDecls()/argNames() now accept std::vector<ir::Argument>.
//
// Prefer cap.route / cap.message instead of hard-coded endpoint/type strings
// when a capability-specific generator wants to honor the new IR metadata.
// -----------------------------------------------------------------------------

}  // namespace koda::dezyne
