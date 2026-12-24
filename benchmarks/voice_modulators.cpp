// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-5: 64 voices with two envelopes and an LFO each, every one driving a Destination,
// cost less than 10 % of one core. An instrument holds 64 notes with the Modulators and
// without, in turns, on one thread. The Destinations are its parameters, note by note. The
// plugin's own work is the same but for taking in what it is sent, so it counts that much.

#include "benchmark.hpp"
#include "cost.hpp"

#include "../tests/plugins/playback_support.hpp"
#include "common/plugin_spec.hpp"

#include <evenflow/engine/envelope.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/project.hpp>

#include <chrono>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace evenflow::benchmark {

Result voice_modulators(const Options& options, JobProgress& progress)
{
    namespace plugins = test_plugins;
    const std::size_t voices = options.brief ? 8 : 64;
    const WorkFolder folder(options.folder);
    engine::Project project(folder.path() / "project");
    project.set_launch_quantization(engine::LaunchQuantization::none());
    const engine::TrackId keys = project.add_midi_track("Keys");
    const engine::PluginInfo plugin = test::found_plugin(plugins::Kind::recorder_instrument);
    const engine::DeviceId instrument = project.set_instrument(keys, plugin);
    (void)project.create_midi_clip(keys, 0);
    // Held for longer than the benchmark plays.
    const engine::Tick length = 400 * 4 * engine::ticks_per_quarter_note;
    project.set_midi_clip_length(project.clip_at(keys, 0), length);
    for (std::size_t n = 0; n < voices; ++n) {
        project.add_midi_note(project.clip_at(keys, 0),
                              {.pitch = static_cast<std::uint8_t>(32 + n),
                               .start = 0,
                               .length = length,
                               .velocity = 100});
    }
    const auto host = [&plugin](engine::Engine& engine) {
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {plugin},
                                      .wait = std::chrono::seconds(10),
                                      .loading = engine::PluginLoading::blocking});
    };
    Player without(project, host);

    const auto drive = [&](engine::ModulatorId source, std::uint32_t parameter) {
        engine::Modulator changed = project.modulator(source);
        if (auto* const envelope = std::get_if<engine::Envelope>(&changed.kind)) {
            envelope->attack_s = 5.0; // so that it moves for a while
            envelope->decay_s = 10.0;
        }
        project.set_modulator(changed);
        project.set_per_voice(source, true);
        if (!project.per_voice(source)) {
            throw std::runtime_error("a Modulator is not per voice");
        }
        (void)project.add_offset(source, engine::PluginParameterDestination{instrument, parameter},
                                 0.3);
    };
    drive(project.add_envelope(keys), plugins::param_gain);
    drive(project.add_envelope(keys), plugins::param_tone);
    const engine::ModulatorId lfo = project.add_lfo(keys);
    project.set_lfo_rate(lfo, 5.0);
    drive(lfo, plugins::param_hidden);
    Player with(project, host);

    const Cost cost = compare(without, with, options.brief ? 20 : 20000,
                              [&](double done) { progress.update(done); });
    if (!with.engine.modulated(
            engine::PluginParameterDestination{instrument, plugins::param_tone})) {
        throw std::runtime_error("the envelopes do not move the instrument");
    }
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(2) << cost.more << " % of one core for " << voices
             << " voices with three Modulators each (target: under 10 %); the notes and the "
                "plugin alone take "
             << cost.base << " %";
    return {.passed = cost.more < 10.0, .measured = measured.str()};
}

} // namespace evenflow::benchmark
