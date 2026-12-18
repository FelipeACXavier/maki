#include "document_service.h"

#include <QThread>
#include <type_traits>

#include "mission_parameter.h"
#include "widgets/properties/mission_parameter_widget.h"

namespace
{
// Mission parameters persist after the plugin is unloaded. Recursively copy
// QString data (including in list, record and map values) into host memory.
// Other members use value types, including the SDK's type reference.
maki::Value ownedValue(const maki::Value& input)
{
  maki::Value result;
  result.data = std::visit(
    [](const auto& value) -> decltype(maki::Value::data) {
      using T = std::decay_t<decltype(value)>;
      if constexpr (std::is_same_v<T, QString>)
        return value.isNull() ? QString{} : QString(value.constData(), value.size());
      else if constexpr (std::is_same_v<T, maki::ListValue>)
      {
        maki::ListValue values;
        values.reserve(value.size());
        for (const auto& item : value)
          values.push_back(ownedValue(item));
        return values;
      }
      else if constexpr (std::is_same_v<T, maki::RecordValue>)
      {
        maki::RecordValue values;
        for (const auto& [key, item] : value)
          values.emplace(key, ownedValue(item));
        return values;
      }
      else if constexpr (std::is_same_v<T, maki::MapValue>)
      {
        maki::MapValue values;
        for (const auto& [key, item] : value)
          values.emplace(ownedValue(key), ownedValue(item));
        return values;
      }
      else
        return value;
    },
    input.data);
  return result;
}
}  // namespace

DocumentService::DocumentService(IDocument& document, maki::MissionParameterWidget& parameters)
    : mDocument(document)
    , mParameters(&parameters)
{
}

QVector<std::shared_ptr<INode>> DocumentService::getnodes() const
{
  return mDocument.getnodes();
}

const koda::types::TypeRegistry* DocumentService::getTypesRegistry() const
{
  return mDocument.getTypesRegistry();
}

QVector<const IParameter*> DocumentService::getparameters() const
{
  return mDocument.getparameters();
}

VoidResult DocumentService::addparameter(const IParameter* parameter)
{
  // if (!mParameters)
  //   return VoidResult::Failed("Mission parameter editor is unavailable");
  // if (QThread::currentThread() != mParameters->thread())
  //   return VoidResult::Failed("Mission parameter changes require the GUI thread");

  // maki::MissionParameter owned;
  // owned.id = parameter.id;
  // owned.name = parameter.name;
  // owned.type = parameter.type;
  // owned.value = ownedValue(parameter.value);

  // // Existing validation, duplicate checks, table update and change signal.
  // // Later the edit command can move into a dedicated document controller
  // // without changing the plugin interface.
  // return mParameters->addParameter(owned);
  return VoidResult::Failed("Not implemented");
}
