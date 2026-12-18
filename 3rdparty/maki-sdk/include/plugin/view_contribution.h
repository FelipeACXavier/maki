#pragma once

#include <QString>
#include <functional>

#include "result.h"

class QGraphicsScene;

namespace maki
{
namespace plugin
{
// id is local to the plugin, for example "simulation".
struct ViewContribution
{
  QString id;
  QString name;
  std::function<VoidResult(QGraphicsScene*)> update;
};
}  // namespace plugin
}  // namespace maki
