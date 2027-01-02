// SPDX-License-Identifier: AGPL-3.0-or-later

#include "groove_list.hpp"

#include <algorithm>
#include <cstddef>

namespace evenflow::app {

GrooveList::GrooveList(const GroovesModel& grooves)
{
    on_open = [this, &grooves] {
        offered_ = grooves.choices();
        juce::StringArray names{"None"};
        for (const GroovesModel::Choice& each : offered_) {
            names.add(juce::String::fromUTF8(each.label().c_str()));
        }
        const engine::Groove* const now = its ? its() : nullptr;
        const auto found = std::ranges::find_if(offered_, [now](const GroovesModel::Choice& each) {
            return now != nullptr && each.is(*now);
        });
        (void)offer(names, found == offered_.end() ? 1
                                                   : static_cast<int>(found - offered_.begin()) + 2);
    };
    on_choice = [this] {
        const int chosen = getSelectedId() - 2;
        on_groove(chosen >= 0 && chosen < static_cast<int>(offered_.size())
                      ? std::optional(offered_[static_cast<std::size_t>(chosen)].groove)
                      : std::nullopt);
    };
}

} // namespace evenflow::app
