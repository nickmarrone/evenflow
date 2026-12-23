// SPDX-License-Identifier: AGPL-3.0-or-later

// What a Project with nothing newer than milestone 1 in it costs, for PERF-7: prints the
// percentage of one core that playing it takes. against_milestone_1.py builds this file as it
// is in this version and in milestone 1's, and compares. So it may only use what both have.

#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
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

double percent_of_a_core(const std::filesystem::path& folder, std::size_t blocks)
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
    engine::Engine engine;
    engine.set_render_threads(1);
    engine.update(project);
    engine::OfflineRenderer renderer(
        engine, engine::AudioFormat{
                    .sample_rate = 48000.0, .max_block_frames = frames, .output_channels = 2});
    if (!engine.launch_scene(project.scenes().front().id)) {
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
    if (argc != 3) {
        std::cerr << "usage: milestone-1-project <new folder> <blocks>\n";
        return 2;
    }
    try {
        const std::filesystem::path folder = argv[1];
        std::filesystem::create_directories(folder);
        std::cout << percent_of_a_core(folder, std::strtoul(argv[2], nullptr, 10)) << '\n';
    } catch (const std::exception& error) {
        std::cerr << "milestone-1-project: " << error.what() << '\n';
        return 3;
    }
    return 0;
}
