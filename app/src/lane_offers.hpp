// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "track_text.hpp"

#include <evenflow/app/lanes_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// Adds the parameters to a menu: those with automation first, and the rest under what they are
// part of. The one chosen goes to `choose`.
inline void add_offers(juce::PopupMenu& menu, const std::vector<LanesModel::Offer>& offers,
                       const std::function<void(const engine::ModulationDestination&)>& choose)
{
    std::vector<std::pair<std::string, juce::PopupMenu>> parts;
    bool automated = false;
    bool line = false;
    for (const LanesModel::Offer& each : offers) {
        const auto chosen = [choose, destination = each.destination] { choose(destination); };
        const juce::String name = utf8(each.name);
        if (each.automated) {
            menu.addItem(each.of.empty() ? name : name + " (" + utf8(each.of) + ")", true,
                         each.open, chosen);
            automated = true;
            continue;
        }
        if (automated && !std::exchange(line, true)) {
            menu.addSeparator();
        }
        if (each.of.empty()) {
            menu.addItem(name, true, each.open, chosen);
            continue;
        }
        // In the order they come; two Devices of one name share theirs.
        auto part = std::ranges::find(parts, each.of, [](const auto& p) { return p.first; });
        if (part == parts.end()) {
            part = parts.insert(parts.end(), {each.of, juce::PopupMenu()});
        }
        part->second.addItem(name, true, each.open, chosen);
    }
    if (!parts.empty()) {
        menu.addSeparator();
    }
    for (auto& [name, items] : parts) {
        menu.addSubMenu(utf8(name), items);
    }
}

} // namespace evenflow::app
