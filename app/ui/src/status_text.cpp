// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/status_text.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>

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

std::optional<engine::Tick> position_from_text(std::string_view text, const engine::Meter& meter)
{
    std::array<std::int64_t, 3> parts{1, 1, 1}; // bar, beat and sixteenth, each from 1 on
    std::size_t count = 0;
    while (true) {
        while (!text.empty() && text.front() == ' ') {
            text.remove_prefix(1);
        }
        int value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc() || value < 1 || count == parts.size()) {
            return std::nullopt;
        }
        parts[count++] = value;
        text.remove_prefix(static_cast<std::size_t>(end - text.data()));
        while (!text.empty() && text.front() == ' ') {
            text.remove_prefix(1);
        }
        if (text.empty()) {
            break;
        }
        if (text.front() != '.') {
            return std::nullopt;
        }
        text.remove_prefix(1);
    }
    const engine::Tick tick = meter.origin
                              + (parts[0] - 1 - meter.bars_before) * meter.signature.ticks_per_bar()
                              + (parts[1] - 1) * meter.signature.ticks_per_beat()
                              + (parts[2] - 1) * (engine::ticks_per_quarter_note / 4);
    return std::max<engine::Tick>(tick, 0);
}

std::string time_left(engine::Tick ticks, const engine::TimeSignature& signature)
{
    constexpr engine::Tick sixteenth = engine::ticks_per_quarter_note / 4;
    const engine::Tick beat = signature.ticks_per_beat();
    const engine::Tick bar = signature.ticks_per_bar();
    // One that has begun counts, so that it says 0.0.1 until it is time. The engine reports
    // up to a sample early, which is not one begun.
    const engine::Tick left = (ticks + sixteenth - 1 - sixteenth / 100) / sixteenth * sixteenth;
    return std::to_string(left / bar) + "." + std::to_string(left % bar / beat) + "."
           + std::to_string(left % bar % beat / sixteenth);
}

} // namespace evenflow::app
