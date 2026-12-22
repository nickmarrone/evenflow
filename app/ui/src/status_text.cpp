// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/status_text.hpp>

namespace evenflow::app {

std::string saved_text(std::optional<std::chrono::seconds> ago)
{
    using namespace std::chrono_literals;
    if (!ago) {
        return "never";
    }
    if (*ago < 1min) {
        return "just now";
    }
    if (*ago < 1h) {
        return std::to_string(*ago / 1min) + " min ago";
    }
    if (*ago < 24h) {
        return std::to_string(*ago / 1h) + " h ago";
    }
    const auto days = *ago / 24h;
    return std::to_string(days) + (days == 1 ? " day ago" : " days ago");
}

std::string clock_sent_text(bool any_output, bool playing)
{
    if (!any_output) {
        return "off";
    }
    return playing ? "sending" : "stopped";
}

std::string position_text(engine::Tick tick, const engine::Meter& meter)
{
    const auto position = engine::bar_beat_tick(tick, meter);
    return std::to_string(position.bar) + "." + std::to_string(position.beat) + "."
           + std::to_string(position.tick / (engine::ticks_per_quarter_note / 4) + 1);
}

} // namespace evenflow::app
