// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"

#include <evenflow/app/grooves_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The list with a clip's groove (GRV-3): none, or one of those that there are, which are only
// looked for when it opens.
class GrooveList final : public ChoiceBox {
public:
    explicit GrooveList(const GroovesModel& grooves);

    // The Project's groove that the clip has, if any. Asked as the list opens.
    std::function<const engine::Groove*()> its;
    std::function<void(const std::optional<engine::Groove>&)> on_groove;

    void show(const std::string& name) // empty for none
    {
        show_text(name.empty() ? juce::String("None") : juce::String::fromUTF8(name.c_str()));
    }

private:
    std::vector<GroovesModel::Choice> offered_;
};

} // namespace evenflow::app
