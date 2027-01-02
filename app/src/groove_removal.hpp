// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/grooves_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>

namespace evenflow::app {

// Removes the groove (GRV-8), after asking over `over` if there is something to say first. Then
// `done` is told what the model said; not if the user keeps it or `over` is gone by then.
void remove_groove(juce::Component& over, GroovesModel& grooves, GroovesModel::Choice choice,
                   std::function<void(std::string)> done);

} // namespace evenflow::app
