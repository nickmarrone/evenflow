// SPDX-License-Identifier: AGPL-3.0-or-later

#include "controller_tables.hpp"

#include <algorithm>
#include <numeric>

namespace evenflow::engine {

void ControllerTables::add(const std::vector<ControllerNode>& all)
{
    controllers_ = all;
    places_ = std::vector<ControllerPlace>(controllers_.size());
    for (const ControllerNode& node : controllers_) {
        last_moves_.resize(std::max(last_moves_.size(), node.place + 1));
    }
    busy_.resize(controllers_.size());
    std::iota(busy_.begin(), busy_.end(), std::size_t{0});
    for (std::size_t n = 0; n < controllers_.size(); ++n) {
        const ControlMessages& control = controllers_[n].mapping.control;
        for (std::size_t number = 0; number < by_number_.size(); ++number) {
            if (control.can_start_with(number)) {
                by_number_[number].push_back(n);
            }
        }
    }
}

void ControllerTables::take_over_from(ControllerTables& previous) noexcept EVENFLOW_REALTIME
{
    for (TriggerNode& node : triggers_) {
        for (const TriggerNode& old : previous.triggers_) {
            if (old.trigger == node.trigger && old.mapping == node.mapping) {
                node.down = old.down;
            }
        }
    }
    for (PadNode& node : pads_) {
        for (PadNode& old : previous.pads_) {
            if (old.mapping.id == node.mapping.id && old.held.size() == node.held.size()) {
                std::ranges::copy(old.held, node.held.begin());
            }
        }
    }
    // Mostly the same ones in the same order, so each search starts after the one found last.
    for (std::size_t next = 0; ControllerNode& node : controllers_) {
        const std::size_t count = previous.controllers_.size();
        for (std::size_t n = 0; n < count; ++n) {
            const std::size_t place = (next + n) % count;
            const ControllerNode& old = previous.controllers_[place];
            if (old.mapping.id == node.mapping.id) {
                if (old.mapping.destination == node.mapping.destination) {
                    node.take_over_from(old);
                    keep_move(node.place, node.number);
                }
                next = place + 1;
                break;
            }
        }
    }
}

} // namespace evenflow::engine
