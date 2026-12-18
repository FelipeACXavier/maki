#pragma once

#include <QIcon>
#include <QString>
#include <QWidget>

#include "result.h"

namespace maki
{
namespace plugin
{
struct Tool
{
  QString id;
  QString name;
  QString description;
  QIcon icon;

  struct InternalTool
  {
    std::function<QWidget*(QWidget* parent)> create;
  };

  struct ExternalTool
  {
    std::function<VoidResult()> launch;
  };

  std::variant<InternalTool, ExternalTool> implementation;
};
}  // namespace plugin
}  // namespace maki
