// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/grid_model.hpp>
#include <evenflow/engine/project.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>

namespace evenflow::app {

// Adds "Colour" to a menu, with the colours on offer and the one that comes by itself.
inline void add_colour_menu(juce::PopupMenu& menu, std::optional<engine::Colour> current,
                            const std::function<void(std::optional<engine::Colour>)>& choose)
{
    juce::PopupMenu colours;
    colours.addItem("Default", true, !current.has_value(), [choose] { choose(std::nullopt); });
    for (const NamedColour& named : colour_choices()) {
        juce::PopupMenu::Item item(juce::String(named.name));
        item.setColour(juce::Colour(named.colour.red, named.colour.green, named.colour.blue))
            .setTicked(current == named.colour)
            .setAction([choose, colour = named.colour] { choose(colour); });
        colours.addItem(item);
    }
    menu.addSubMenu("Colour", colours);
}

} // namespace evenflow::app
