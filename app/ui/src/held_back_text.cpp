// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/held_back_text.hpp>

#include <algorithm>
#include <cstdio>

namespace evenflow::app {

namespace {

// Empty for what nobody hears.
std::string time_text(const engine::Engine& engine, std::size_t frames)
{
    const double ms = 1000.0 * static_cast<double>(frames)
                      / static_cast<double>(std::max<std::uint32_t>(engine.device_rate(), 1));
    if (ms < 0.1) {
        return {};
    }
    char text[32];
    std::snprintf(text, sizeof text, "+%.*f ms", ms < 9.95 ? 1 : 0, ms);
    return text;
}

} // namespace

std::string held_back_text(const engine::Engine& engine, const engine::Project& project,
                           engine::TrackId track)
{
    std::string text;
    for (const engine::HeldBack& each : engine.held_back(track)) {
        const std::string time = time_text(engine, each.frames);
        if (time.empty()) {
            continue;
        }
        const auto by = std::ranges::find(project.tracks(), each.by, &engine::Track::id);
        text += text.empty() ? "" : ", ";
        text += time + " by " + (by != project.tracks().end() ? by->name : std::string("Main"));
    }
    return text;
}

std::string held_back_in_all(const engine::Engine& engine, engine::TrackId track)
{
    std::size_t frames = 0;
    for (const engine::HeldBack& each : engine.held_back(track)) {
        frames += each.frames;
    }
    return time_text(engine, frames);
}

} // namespace evenflow::app
