// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-20: 64 CV modules of four channels or segments each, all of them mapped, cost at most 2 %
// of one core. The same Project plays with them and without, in turns, on one thread. Without
// them the LFO that feeds them moves the same 64 controls itself, so that what is measured is the
// modules and their cables.

#include "benchmark.hpp"
#include "cost.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project.hpp>

#include <array>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace evenflow::benchmark {

namespace {

constexpr std::size_t target_count = 64; // PERF-20
constexpr double target_percent = 2.0;
constexpr std::size_t channels = 4;

// Of a module: what is played into each of its channels, and what comes out.
struct Jacks {
    std::array<std::size_t, channels> inputs{};
    std::size_t output = 0;
};

engine::ModulatorId add_module(engine::Project& project, std::size_t number, Jacks& jacks)
{
    const auto each = [&jacks](std::size_t first, std::size_t settings) {
        for (std::size_t n = 0; n < channels; ++n) {
            jacks.inputs[n] = first + n * settings;
        }
    };
    switch (number % 4) {
    case 0: {
        engine::Attenuverter tool;
        tool.offset = 0.1;
        tool.channels.assign(channels, {.level = 0.5});
        each(engine::Attenuverter::channel, engine::Attenuverter::Channel::count);
        jacks.output = engine::Attenuverter::mix;
        return project.add_module(tool);
    }
    case 1: {
        engine::Vca tool;
        tool.channels.assign(channels, {.level = 0.25});
        each(0, engine::Vca::Channel::count);
        jacks.output = engine::Vca::mix;
        return project.add_module(tool);
    }
    case 2: {
        engine::Keyframes tool;
        tool.keyframes = {{.position = 0.2}, {.position = 0.8}};
        tool.keyframes.back().levels.fill(0.5);
        tool.position = 0.5;
        each(engine::Keyframes::channel, engine::Keyframes::Channel::count);
        jacks.output = tool.mix();
        return project.add_module(tool);
    }
    default: break;
    }
    engine::Segments tool;
    tool.loop = tool.for_ever = true;
    tool.loop_last = static_cast<int>(channels);
    tool.segments.clear();
    for (std::size_t n = 0; n < channels; ++n) {
        tool.segments.push_back({.id = static_cast<int>(n) + 1,
                                 .time_s = 0.05 * static_cast<double>(n + 1),
                                 .bend = 0.5});
    }
    each(std::size_t{engine::Segments::segment} + engine::Segments::Segment::volts,
         engine::Segments::Segment::count);
    jacks.output = engine::Segments::curve;
    return project.add_module(tool);
}

} // namespace

Result cv_modules(const Options& options, JobProgress& progress)
{
    const std::size_t count = options.brief ? 8 : target_count;
    const WorkFolder folder(options.folder);
    const auto cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache");
    const auto file = folder.path() / "loop.wav";
    const int beats = options.brief ? 4 : 240; // longer than the benchmark plays
    test::write_file(file, loop_file(48000, 120.0, beats, 0));

    const auto player = [&](bool with_modules) {
        engine::Project project(folder.path() / (with_modules ? "with" : "without"),
                                engine::Project::default_scene_count, {.cache = cache});
        project.set_launch_quantization(engine::LaunchQuantization::none());
        const engine::ModulatorId lfo = project.add_lfo();
        project.set_lfo_rate(lfo, 5.0);
        for (std::size_t n = 0; n < count; ++n) {
            const engine::TrackId track = project.add_audio_track("Loop");
            project.set_track_volume(track, -30.0);
            (void)project.import_audio_clip(track, 0, file);
            engine::ModuleOutput from(lfo, 0);
            if (with_modules) {
                Jacks jacks;
                const engine::ModulatorId module = add_module(project, n, jacks);
                for (const std::size_t input : jacks.inputs) {
                    (void)project.add_offset(
                        from, engine::ModulatorSettingDestination{module, input}, 0.5);
                }
                from = engine::ModuleOutput(module, jacks.output);
            }
            (void)project.add_offset(from, engine::TrackVolumeDestination{track}, 0.2);
        }
        auto made = std::make_unique<Player>(project);
        if (!made->engine.modulated(
                engine::TrackVolumeDestination{project.tracks().back().id})) {
            throw std::runtime_error("the modules do not move the volumes");
        }
        return made;
    };
    const auto without = player(false);
    const auto with = player(true);
    const Cost cost = compare(*without, *with, options.brief ? 20 : 20000,
                              [&](double done) { progress.update(done); });

    std::ostringstream measured;
    measured << std::fixed << std::setprecision(2) << cost.more << " % of one core for " << count
             << " CV modules of " << channels << " channels (target: at most " << target_percent
             << " %); the tracks and the LFO alone take " << cost.base << " %";
    return {.passed = cost.more <= target_percent, .measured = measured.str()};
}

} // namespace evenflow::benchmark
