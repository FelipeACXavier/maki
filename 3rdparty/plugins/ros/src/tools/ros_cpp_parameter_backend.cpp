// Include ROS headers before Qt's signals/slots macros.
#include <rclcpp/rclcpp.hpp>
#include <rcl_interfaces/srv/list_parameters.hpp>
#include <rcl_interfaces/srv/get_parameters.hpp>
#include <rcl_interfaces/srv/describe_parameters.hpp>
#include <rcl_interfaces/srv/set_parameters_atomically.hpp>

#include "ros_cpp_parameter_backend.h"
#include "ros_cpp_parameter_values.h"
#include "ros_cpp_graph.h"

#include <QJsonArray>
#include <QMutexLocker>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace maki
{
namespace
{
using namespace std::chrono_literals;
using List = rcl_interfaces::srv::ListParameters;
using Get = rcl_interfaces::srv::GetParameters;
using Describe = rcl_interfaces::srv::DescribeParameters;
using Set = rcl_interfaces::srv::SetParametersAtomically;
using Descriptor = rcl_interfaces::msg::ParameterDescriptor;
using Clock = std::chrono::steady_clock;
using ros_parameters::typeName;
using ros_parameters::valueText;
using ros_parameters::parseValue;

QString text(const std::string& value) { return QString::fromStdString(value); }
QJsonObject failure(const QString& message) { return {{"ok", false}, {"error", message}}; }

rclcpp::ExecutorOptions executorOptions(const rclcpp::Context::SharedPtr& context)
{
  rclcpp::ExecutorOptions options;
  options.context = context;
  return options;
}

template<typename Service>
using Clients = std::map<std::string, typename rclcpp::Client<Service>::SharedPtr>;

template<typename Service>
using Requests = std::map<std::string, std::shared_ptr<typename Service::Request>>;

template<typename Service>
struct Reply
{
  std::shared_ptr<typename Service::Response> response;
  QString error;
};

// Issue requests to all discovered nodes before waiting for responses. A single
// deadline bounds each batch, even when multiple nodes are unavailable.
class Session
{
public:
  Session(const rclcpp::Context::SharedPtr& context, QThread& worker)
    : mWorker(worker), mExecutor(executorOptions(context))
  {
    auto id = QUuid::createUuid().toString(QUuid::Id128).left(12);
    rclcpp::NodeOptions options;
    options.context(context).use_global_arguments(false).start_parameter_services(false)
        .start_parameter_event_publisher(false).enable_rosout(false);
    mNode = std::make_shared<rclcpp::Node>((QStringLiteral("maki_parameter_tool_") + id).toStdString(), options);
    mExecutor.add_node(mNode);
  }

  QJsonObject execute(const QJsonObject& request)
  {
    const auto operation = request.value("operation").toString();
    if (operation == "list") return list();
    if (operation == "graph")
    {
      settleDiscovery();
      return inspectRosGraph(*mNode);
    }
    if (operation == "set") return set(request);
    return failure(QStringLiteral("Unknown operation"));
  }

private:
  QThread& mWorker;
  rclcpp::Node::SharedPtr mNode;
  rclcpp::executors::SingleThreadedExecutor mExecutor;
  Clients<List> mListClients;
  Clients<Get> mGetClients;
  Clients<Describe> mDescribeClients;
  Clients<Set> mSetClients;
  bool mFirstList = true;

  bool stopping() const { return mWorker.isInterruptionRequested(); }

  template<typename Service>
  std::map<std::string, Reply<Service>> call(Clients<Service>& cache, const Requests<Service>& requests)
  {
    using Client = rclcpp::Client<Service>;
    struct Pending
    {
      typename Client::SharedPtr client;
      std::shared_ptr<typename Service::Request> request;
      std::optional<typename Client::FutureAndRequestId> future;
    };
    std::map<std::string, Pending> pending;
    std::map<std::string, Reply<Service>> results;
    for (const auto& [name, request] : requests)
    {
      try
      {
        auto& client = cache[name];
        if (!client) client = mNode->create_client<Service>(name);
        pending.emplace(name, Pending{client, request, std::nullopt});
      }
      catch (const std::exception& error)
      {
        results[name].error = QString::fromUtf8(error.what());
      }
    }
    const auto deadline = Clock::now() + 5s;
    QString batchError;
    while (!pending.empty() && !stopping() && Clock::now() < deadline)
    {
      for (auto it = pending.begin(); it != pending.end();)
      {
        auto& item = it->second;
        try
        {
          if (!item.future && item.client->service_is_ready())
            item.future.emplace(item.client->async_send_request(item.request));
          if (item.future && item.future->wait_for(0ms) == std::future_status::ready)
          {
            results[it->first].response = item.future->get();
            it = pending.erase(it);
            continue;
          }
        }
        catch (const std::exception& error)
        {
          if (item.future) item.client->remove_pending_request(*item.future);
          results[it->first].error = QString::fromUtf8(error.what());
          it = pending.erase(it);
          continue;
        }
        ++it;
      }
      if (!pending.empty() && !stopping())
      {
        try { mExecutor.spin_once(20ms); }
        catch (const std::exception& error)
        {
          batchError = QString::fromUtf8(error.what());
          break;
        }
      }
    }
    for (auto& [name, item] : pending)
    {
      if (item.future) item.client->remove_pending_request(*item.future);
      results[name].error = !batchError.isEmpty() ? batchError : (stopping() ? QStringLiteral("Request cancelled") :
          (item.future ? QStringLiteral("Service response timed out") : QStringLiteral("Service unavailable")));
    }
    return results;
  }

  template<typename Service, typename Graph>
  void prune(Clients<Service>& clients, const Graph& graph)
  {
    for (auto it = clients.begin(); it != clients.end();)
      if (graph.find(it->first) == graph.end()) it = clients.erase(it);
      else ++it;
  }

  void settleDiscovery()
  {
    // Discovery runs in DDS while the persistent node is alive. Give a newly
    // created participant a short initial window, not a delay on each refresh.
    if (mFirstList)
    {
      const auto deadline = Clock::now() + 750ms;
      while (!stopping() && Clock::now() < deadline) mExecutor.spin_once(25ms);
      mFirstList = false;
    }
  }

  QJsonObject list()
  {
    settleDiscovery();
    const auto services = mNode->get_service_names_and_types();
    prune<List>(mListClients, services);
    prune<Get>(mGetClients, services);
    prune<Describe>(mDescribeClients, services);
    prune<Set>(mSetClients, services);
    constexpr std::string_view suffix = "/list_parameters";
    std::map<std::string, QJsonObject> rows;
    Requests<List> listRequests;
    for (const auto& [service, types] : services)
    {
      if (!service.ends_with(suffix) || std::find(types.begin(), types.end(), "rcl_interfaces/srv/ListParameters") == types.end())
        continue;
      const auto name = service.substr(0, service.size() - suffix.size());
      rows[name] = {{"name", text(name)}, {"parameters", QJsonArray{}}, {"error", ""}};
      auto request = std::make_shared<List::Request>();
      request->depth = 0;
      listRequests[service] = request;
    }
    const auto listed = call<List>(mListClients, listRequests);
    Requests<Get> getRequests;
    Requests<Describe> describeRequests;
    for (auto& [name, row] : rows)
    {
      const auto& response = listed.at(name + "/list_parameters");
      if (!response.response)
      {
        row.insert("error", response.error);
        continue;
      }
      auto parameters = response.response->result.names;
      if (parameters.empty()) continue;
      std::sort(parameters.begin(), parameters.end());
      auto get = std::make_shared<Get::Request>();
      auto describe = std::make_shared<Describe::Request>();
      get->names = describe->names = std::move(parameters);
      getRequests[name + "/get_parameters"] = get;
      describeRequests[name + "/describe_parameters"] = describe;
    }
    const auto values = call<Get>(mGetClients, getRequests);
    const auto descriptors = call<Describe>(mDescribeClients, describeRequests);
    for (auto& [name, row] : rows)
    {
      auto request = getRequests.find(name + "/get_parameters");
      if (request == getRequests.end()) continue;
      const auto& names = request->second->names;
      const auto& valueReply = values.at(request->first);
      const auto& descriptorReply = descriptors.at(name + "/describe_parameters");
      if (!valueReply.response || valueReply.response->values.size() != names.size())
      {
        row.insert("error", valueReply.error.isEmpty() ? QStringLiteral("Unexpected get_parameters response") : valueReply.error);
        continue;
      }
      const bool descriptorAvailable = descriptorReply.response && descriptorReply.response->descriptors.size() == names.size();
      if (!descriptorAvailable)
        row.insert("error", descriptorReply.error.isEmpty() ? QStringLiteral("Unexpected describe_parameters response") : descriptorReply.error);
      QJsonArray parameters;
      for (size_t i = 0; i < names.size(); ++i)
      {
        const auto& value = valueReply.response->values[i];
        const auto* descriptor = descriptorAvailable ? &descriptorReply.response->descriptors[i] : nullptr;
        const int editType = value.type ? value.type : (descriptor ? descriptor->type : 0);
        const bool readOnly = !descriptor || descriptor->read_only;
        QStringList constraints;
        if (descriptor)
        {
          if (!descriptor->additional_constraints.empty()) constraints.append(text(descriptor->additional_constraints));
          for (const auto& range : descriptor->integer_range)
            constraints.append(QStringLiteral("Integer range: %1 to %2, step %3").arg(static_cast<qlonglong>(range.from_value)).arg(static_cast<qlonglong>(range.to_value)).arg(static_cast<qulonglong>(range.step)));
          for (const auto& range : descriptor->floating_point_range)
            constraints.append(QStringLiteral("Double range: %1 to %2, step %3").arg(range.from_value).arg(range.to_value).arg(range.step));
        }
        parameters.append(QJsonObject{{"name", text(names[i])}, {"type", typeName(value.type)},
          {"typeId", editType}, {"editType", typeName(editType)}, {"value", valueText(value)},
          {"editable", !readOnly && editType >= 1 && editType <= 9}, {"readOnly", readOnly},
          {"description", descriptor ? text(descriptor->description) : QStringLiteral("Parameter descriptor unavailable; editing disabled.")},
          {"constraints", constraints.join('\n')}, {"dynamicTyping", descriptor && descriptor->dynamic_typing}});
      }
      row.insert("parameters", parameters);
    }
    QJsonArray nodes;
    for (const auto& [name, row] : rows) nodes.append(row);
    return {{"ok", true}, {"nodes", nodes}};
  }

  QJsonObject set(const QJsonObject& request)
  {
    const auto node = request.value("node").toString().toStdString();
    const auto name = request.value("name").toString().toStdString();
    const auto type = request.value("typeId").toInt();
    const auto newValue = parseValue(request.value("value").toString(), type);
    auto get = std::make_shared<Get::Request>();
    get->names = {name};
    auto describe = std::make_shared<Describe::Request>();
    describe->names = {name};
    const auto getName = node + "/get_parameters";
    const auto descName = node + "/describe_parameters";
    const auto value = call<Get>(mGetClients, Requests<Get>{{getName, get}}).at(getName);
    const auto descriptor = call<Describe>(mDescribeClients, Requests<Describe>{{descName, describe}}).at(descName);
    if (!value.response || value.response->values.size() != 1)
      return failure(value.error.isEmpty() ? QStringLiteral("Could not read current parameter") : value.error);
    if (!descriptor.response || descriptor.response->descriptors.size() != 1)
      return failure(descriptor.error.isEmpty() ? QStringLiteral("Could not read parameter descriptor") : descriptor.error);
    const auto& oldValue = value.response->values.front();
    const auto& meta = descriptor.response->descriptors.front();
    if (meta.read_only) return failure(QStringLiteral("This parameter is read-only"));
    if ((oldValue.type ? oldValue.type : meta.type) != type) return failure(QStringLiteral("Parameter type changed; refresh before editing"));
    if (valueText(oldValue) != request.value("previous").toString()) return failure(QStringLiteral("Parameter value changed; refresh before editing"));
    if (stopping()) return failure(QStringLiteral("Request cancelled"));
    rcl_interfaces::msg::Parameter parameter;
    parameter.name = name;
    parameter.value = newValue;
    auto update = std::make_shared<Set::Request>();
    update->parameters.push_back(parameter);
    const auto setName = node + "/set_parameters_atomically";
    const auto reply = call<Set>(mSetClients, Requests<Set>{{setName, update}}).at(setName);
    if (!reply.response) return failure(QStringLiteral("Set result unavailable (%1); refresh to verify the current value").arg(reply.error));
    if (!reply.response->result.successful)
      return failure(reply.response->result.reason.empty() ? QStringLiteral("The ROS node rejected the value") : text(reply.response->result.reason));
    return {{"ok", true}};
  }
};
}  // namespace

RosCppParameterBackend::RosCppParameterBackend(QObject* parent) : QThread(parent) {}
RosCppParameterBackend::~RosCppParameterBackend() { stop(); }

bool RosCppParameterBackend::submit(const QJsonObject& request)
{
  QMutexLocker lock(&mMutex);
  if (mStopping || mPending) return false;
  mPending = request;
  mWake.wakeOne();
  return true;
}

void RosCppParameterBackend::stop()
{
  requestInterruption();
  {
    QMutexLocker lock(&mMutex);
    mStopping = true;
    mPending.reset();
    mWake.wakeAll();
  }
  wait();
}

void RosCppParameterBackend::run()
{
  // Use a private context instead of rclcpp::init()/shutdown(), which would
  // affect other ROS users and install signal handlers in the MAKI process.
  auto context = std::make_shared<rclcpp::Context>();
  bool initialized = false;
  try
  {
    context->init(0, nullptr);
    Session session(context, *this);
    initialized = true;
    while (!isInterruptionRequested())
    {
      QJsonObject request;
      {
        QMutexLocker lock(&mMutex);
        while (!mStopping && !mPending) mWake.wait(&mMutex);
        if (mStopping) break;
        request = std::move(*mPending);
        mPending.reset();
      }
      try
      {
        const auto response = session.execute(request);
        if (!isInterruptionRequested()) emit responseReady(response);
      }
      catch (const std::exception& error)
      {
        if (!isInterruptionRequested()) emit responseReady(failure(QString::fromUtf8(error.what())));
      }
    }
  }
  catch (const std::exception& error)
  {
    if (!isInterruptionRequested() && !initialized) emit initializationFailed(QString::fromUtf8(error.what()));
  }
  try
  {
    if (context->is_valid()) context->shutdown("MAKI parameter tool closed");
  }
  catch (const std::exception&)
  {
    // The local context has no other users. Its destructor releases resources.
  }
  QMutexLocker lock(&mMutex);
  mStopping = true;
  mPending.reset();
}
}  // namespace maki
