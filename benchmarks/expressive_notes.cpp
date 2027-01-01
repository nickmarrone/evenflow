// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-23: 32 MIDI Tracks with three MIDI effects, a groove and 16 voices of MPE each play
// without dropouts. Every note has a bend, a pressure and a slide that move all the time, and
// goes to a plugin that takes them for each note.

#include "benchmark.hpp"
#include "paced_playback.hpp"
#include "projects.hpp"

#include "../tests/plugins/playback_support.hpp"
#include "common/plugin_spec.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/groove.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/project.hpp>

#include <chrono>
#include <string>
#include <utility>

namespace evenflow::benchmark {

namespace {

constexpr engine::Tick quarter = engine::ticks_per_quarter_note;

// To and fro, with a point every 1/32.
engine::NoteCurves moving(std::size_t note, engine::Tick length)
{
    using Kind = engine::NoteExpressionKind;
    engine::NoteCurves curves;
    for (const auto& [kind, low, high] : {std::tuple{Kind::bend, -0.5, 0.5},
                                          std::tuple{Kind::pressure, 0.2, 0.9},
                                          std::tuple{Kind::slide, 0.1, 0.8}}) {
        engine::AutomationPoints points;
        for (engine::Tick at = 0; at < length; at += quarter / 8) {
            points.push_back({.tick = at,
                              .value = (at / (quarter / 8) + static_cast<engine::Tick>(note)) % 2 == 0
                                           ? low
                                           : high});
        }
        curves = curves.with(kind, std::move(points));
    }
    return curves;
}

} // namespace

Result expressive_notes(const Options& options, JobProgress& progress)
{
    using engine::EffectKind;
    const std::size_t tracks = options.brief ? 2 : 32;
    constexpr std::size_t voices = 16;
    const WorkFolder folder(options.folder);
    engine::Project project = project_in(folder);
    const engine::PluginInfo plugin = test::found_plugin(test_plugins::Kind::recorder_instrument);
    const engine::GrooveId groove = project.add_groove(engine::factory_grooves().front());
    for (std::size_t t = 0; t < tracks; ++t) {
        const engine::TrackId track = project.add_midi_track("Keys");
        project.set_track_volume(track, -30.0);
        (void)project.set_instrument(track, plugin);
        for (const EffectKind kind : {EffectKind::scale, EffectKind::velocity, EffectKind::random}) {
            (void)project.add_device(track, engine::EffectDevice::of(kind));
        }
        (void)project.create_midi_clip(track, 0);
        const engine::ClipId clip = project.clip_at(track, 0);
        project.set_midi_clip_length(clip, 2 * bar);
        // Sixteen at a time, struck anew every bar, one after the other.
        for (std::size_t n = 0; n < 2 * voices; ++n) {
            const engine::Tick start =
                static_cast<engine::Tick>(n / voices) * bar
                + static_cast<engine::Tick>(n % voices) * quarter / 16;
            const engine::Tick length = bar - quarter;
            project.add_midi_note(clip, {.pitch = static_cast<std::uint8_t>(36 + 3 * (n % voices)),
                                         .start = start,
                                         .length = length,
                                         .velocity = 100,
                                         .curves = moving(n, length)});
        }
        project.set_clip_groove(clip, engine::GrooveUse{.groove = groove, .random = 20});
        progress.update(0.1 * static_cast<double>(t) / static_cast<double>(tracks));
    }
    Pace pace;
    pace.set_up = [&plugin](engine::Engine& engine) {
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {plugin},
                                      .wait = std::chrono::seconds(10),
                                      .loading = engine::PluginLoading::blocking});
    };
    return play_on_time(project,
                        std::to_string(tracks) + " MIDI Tracks with three MIDI effects, a groove and "
                            + std::to_string(voices) + " voices that bend",
                        options, progress, 0.1, {}, pace);
}

} // namespace evenflow::benchmark
