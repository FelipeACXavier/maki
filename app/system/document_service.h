#pragma once

#include <QPointer>

#include "mission_parameter.h"
#include "plugin/idocument.h"

namespace maki
{
class MissionParameterWidget;
}

// Shared host-side facade. SaveInfo keeps its existing IDocument queries;
// commands use the application's existing editing path.
class DocumentService final : public IDocument
{
public:
  DocumentService(IDocument& document, maki::MissionParameterWidget& parameters);

  QVector<std::shared_ptr<INode>> getnodes() const override;
  const koda::types::TypeRegistry* getTypesRegistry() const override;
  QVector<const IParameter*> getparameters() const override;
  VoidResult addparameter(const IParameter* parameter) override;

private:
  IDocument& mDocument;
  QPointer<maki::MissionParameterWidget> mParameters;
};
