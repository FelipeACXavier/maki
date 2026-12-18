#pragma once

#include <QPointer>
#include <QVector>

namespace maki { class ControlWidget; }

// The host owns simulation widgets handed over by a plugin. Track
// detached and deferred-deletion widgets as well as visible widgets.
class PluginControlTracker
{
public:
  PluginControlTracker();
  ~PluginControlTracker();
  void track(maki::ControlWidget* widget);
  void clear();

private:
  QVector<QPointer<maki::ControlWidget>> mWidgets;
};
