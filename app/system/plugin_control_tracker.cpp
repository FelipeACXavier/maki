#include "plugin_control_tracker.h"

#include <algorithm>
#include <utility>
#include "control_widget.h"

PluginControlTracker::PluginControlTracker() = default;
PluginControlTracker::~PluginControlTracker() { clear(); }

void PluginControlTracker::track(maki::ControlWidget* widget)
{
  if (!widget)
    return;
  mWidgets.erase(std::remove_if(mWidgets.begin(), mWidgets.end(),
      [](const auto& entry) { return entry.isNull(); }), mWidgets.end());
  if (std::none_of(mWidgets.cbegin(), mWidgets.cend(),
      [widget](const auto& entry) { return entry.data() == widget; }))
    mWidgets.append(QPointer<maki::ControlWidget>(widget));
}

void PluginControlTracker::clear()
{
  auto widgets = std::exchange(mWidgets, QVector<QPointer<maki::ControlWidget>>{});
  for (const auto& widget : widgets)
    if (widget)
      delete widget.data();
}
