// SPDX-License-Identifier: AGPL-3.0-or-later

// What a Project with nothing newer than milestone 1, 2, 3 or 4 in it costs, for PERF-7,
// PERF-12, PERF-19 and PERF-26: prints the percentage of one core that playing it takes. against_milestone.py builds this file
// as it is in this version and in the earlier one, and compares. So it may only use what both
// have.

#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>
#if __has_include(<evenflow/engine/effects.hpp>)
#define EVENFLOW_HAS_MILESTONE_2 1
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#endif

#if __has_include(<evenflow/engine/automation.hpp>)
#define EVENFLOW_HAS_MILESTONE_3 1
#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/tempo_map.hpp>
#endif

#if __has_include(<evenflow/engine/outboard.hpp>)
#define EVENFLOW_HAS_MILESTONE_4 1
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace evenflow;

// `count` seconds of a chord and a click on every beat.
test::Bytes loop(int seconds, unsigned variant)
{
    test::Bytes data;
    for (int n = 0; n < seconds * 48000; ++n) {
        const double at = n / 48000.0;
        const double click = std::exp(-std::fmod(at, 0.5) * 60.0);
        for (const double detune : {1.0, 1.003}) {
            const double tone = std::sin(2.0 * 3.14159265358979 * (110.0 + 7.0 * variant) * detune * at);
            test::append_i16(data, static_cast<std::int16_t>(8000.0 * (tone + click)));
        }
    }
    return test::wav_file({.sample_rate = 48000}, data);
}

// Edits the clip in the track's first Slot by the arguments that name it: milestone 1 names a
// clip by its Slot, later versions by its id.
template <typename Project>
void edit_first_clip(const Project& project, engine::TrackId track, auto edit)
{
    if constexpr (requires { project.clip_at(track, 0); }) {
        edit(project.clip_at(track, 0));
    } else {
        edit(track, 0);
    }
}

// Groups of four tracks, an equaliser on each track, and a Send from each to a reverb.
void add_milestone_2([[maybe_unused]] engine::Project& project)
{
#ifdef EVENFLOW_HAS_MILESTONE_2
    std::vector<engine::TrackId> tracks;
    for (const engine::Track& track : project.tracks()) {
        tracks.push_back(track.id);
    }
    const engine::TrackId reverb = project.add_return("Reverb");
    (void)project.add_device(reverb, engine::EffectDevice::of(engine::EffectKind::reverb));
    for (const engine::TrackId track : tracks) {
        (void)project.add_device(track, engine::EffectDevice::of(engine::EffectKind::parametric_eq));
        project.set_send_level(track, reverb, -18.0);
    }
    for (std::size_t n = 0; n + 4 <= tracks.size(); n += 4) {
        const auto first = tracks.begin() + static_cast<std::ptrdiff_t>(n);
        (void)project.group_tracks({first, first + 4}, "Group");
    }
#else
    throw std::runtime_error("this version is older than milestone 2");
#endif
}

// Each track's clip on the Timeline too, a bar at a time, with automation of its volume and
// pan and a ramp of the tempo.
void add_milestone_3([[maybe_unused]] engine::Project& project)
{
#ifdef EVENFLOW_HAS_MILESTONE_3
    constexpr engine::Tick bar = 4 * engine::ticks_per_quarter_note;
    constexpr engine::Tick bars = 64;
    std::vector<engine::TrackId> tracks;
    for (const engine::Track& track : project.tracks()) {
        if (track.kind == engine::TrackKind::audio || track.kind == engine::TrackKind::midi) {
            tracks.push_back(track.id);
        }
    }
    for (const engine::TrackId track : tracks) {
        const engine::TimelineClip whole = project.as_on_timeline(project.clip_at(track, 0));
        engine::AutomationPoints volume;
        engine::AutomationPoints pan;
        for (engine::Tick at = 0; at < bars; ++at) {
            engine::TimelineClip placed = whole;
            placed.length = bar;
            (void)project.place_clip(track, std::move(placed), at * bar);
            volume.push_back({.tick = at * bar, .value = at % 2 == 0 ? -30.0 : -24.0});
            pan.push_back({.tick = at * bar, .value = at % 2 == 0 ? -0.5 : 0.5});
        }
        project.set_automation(engine::TrackVolumeDestination{track}, std::move(volume));
        project.set_automation(engine::TrackPanDestination{track}, std::move(pan));
    }
    using engine::Tempo;
    project.set_tempo_changes(
        {{.tick = 0, .tempo = Tempo::from_bpm(120.0), .ramps = true},
         {.tick = bars * bar, .tempo = Tempo::from_bpm(126.0)}});
#else
    throw std::runtime_error("this version is older than milestone 3");
#endif
}

// A quarter of the clips in Slices, and for every other track an attenuverter between an LFO and
// its pan.
void add_milestone_4([[maybe_unused]] engine::Project& project)
{
#ifdef EVENFLOW_HAS_MILESTONE_4
    std::vector<engine::TrackId> tracks;
    for (const engine::Track& track : project.tracks()) {
        if (track.kind == engine::TrackKind::audio) {
            tracks.push_back(track.id);
        }
    }
    const engine::ModulatorId lfo = project.add_lfo();
    project.set_lfo_rate(lfo, 3.0);
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        if (n % 4 == 2) {
            project.set_clip_stretch_mode(project.clip_at(tracks[n], 0),
                                          engine::StretchMode::slices);
        }
        if (n % 2 == 0) {
            engine::Attenuverter tool;
            tool.channels.assign(1, {.level = 0.5});
            const engine::ModulatorId module = project.add_module(tool);
            (void)project.add_offset(
                engine::ModuleOutput(lfo, 0),
                engine::ModulatorSettingDestination{module, engine::Attenuverter::channel}, 0.5);
            (void)project.add_offset(engine::ModuleOutput(module, engine::Attenuverter::mix),
                                     engine::TrackPanDestination{tracks[n]}, 0.1);
        }
    }
#else
    throw std::runtime_error("this version is older than milestone 4");
#endif
}

double percent_of_a_core(const std::filesystem::path& folder, std::size_t blocks, int milestone)
{
    constexpr std::size_t frames = 128;
    engine::Project project(
        folder / "project", engine::Project::default_scene_count,
        {.cache = std::make_shared<engine::DecodeCache>(folder / "cache")});
    project.set_launch_quantization(engine::LaunchQuantization::none());
    for (unsigned t = 0; t < 32; ++t) {
        const auto file = folder / ("loop" + std::to_string(t) + ".wav");
        test::write_file(file, loop(8, t));
        const engine::TrackId track = project.add_audio_track("Loop");
        project.set_track_volume(track, -24.0);
        (void)project.import_audio_clip(track, 0, file, true);
        const auto mode = t % 4 == 0 ? engine::StretchMode::high_quality
                                     : engine::StretchMode::repitch;
        edit_first_clip(project, track,
                        [&](auto... clip) { project.set_clip_stretch_mode(clip..., mode); });
        if (t % 4 == 1) {
            const engine::ModulatorId lfo = project.add_lfo();
            project.set_lfo_rate(lfo, 1.0 + t);
            (void)project.add_offset(lfo, engine::TrackVolumeDestination{track}, 0.2);
        }
    }
    for (int t = 0; t < 16; ++t) {
        const engine::TrackId track = project.add_midi_track("Notes");
        (void)project.create_midi_clip(track, 0);
        for (int n = 0; n < 16; ++n) {
            const engine::MidiNote note{.pitch = static_cast<std::uint8_t>(40 + n),
                                        .start = n * engine::ticks_per_quarter_note / 4,
                                        .length = engine::ticks_per_quarter_note / 8,
                                        .velocity = 100};
            edit_first_clip(project, track,
                            [&](auto... clip) { project.add_midi_note(clip..., note); });
        }
    }
    if (milestone >= 2) {
        add_milestone_2(project);
    }
    if (milestone >= 4) {
        add_milestone_4(project); // whose clips are then laid out
    }
    if (milestone >= 3) {
        add_milestone_3(project);
    }
    engine::Engine engine;
    engine.set_render_threads(1);
    engine.update(project);
    engine::OfflineRenderer renderer(
        engine, engine::AudioFormat{
                    .sample_rate = 48000.0, .max_block_frames = frames, .output_channels = 2});
    if (milestone >= 3) {
        if (!engine.transport().play()) {
            throw std::runtime_error("the engine did not play");
        }
    } else if (!engine.launch_scene(project.scenes().front().id)) {
        throw std::runtime_error("the engine took no launch");
    }
    (void)renderer.render(64 * frames);
    // The sum rather than the median: a stretch step comes only every few blocks. In several
    // stretches, of which the fastest was disturbed least.
    double least = 1e9;
    for (int part = 0; part < 5; ++part) {
        const auto begin = std::chrono::steady_clock::now();
        (void)renderer.render(blocks * frames);
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - begin;
        least = std::min(least, took.count());
    }
    return 100.0 * least / (static_cast<double>(blocks * frames) / 48000.0);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 4) {
        std::cerr << "usage: earlier-project <new folder> <blocks> <milestone, 1 to 4>\n";
        return 2;
    }
    try {
        const std::filesystem::path folder = argv[1];
        std::filesystem::create_directories(folder);
        std::cout << percent_of_a_core(folder, std::strtoul(argv[2], nullptr, 10),
                                       std::atoi(argv[3])) << '\n';
    } catch (const std::exception& error) {
        std::cerr << "earlier-project: " << error.what() << '\n';
        return 3;
    }
    return 0;
}
