// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-21: 1000 controller mappings with 32 knobs moved at once cost at most 2 % of one core.
// Each mapping has a knob of its own, and 32 of them move in every block. The same Project gets
// the same messages with the mappings and without, in turns, on one thread. What it costs if the
// 32 knobs move all 1000 controls is told too, without a target.

#include "benchmark.hpp"
#include "cost.hpp"

#include "../tests/support/device.hpp"

#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace evenflow::benchmark {

namespace {

constexpr std::size_t knobs = 32;
constexpr double target_percent = 2.0;

struct Desk {
    Desk(const engine::Project& project, std::size_t apart)
        : apart_(apart), device(engine, {.sample_rate = sample_rate,
                          .max_block_frames = block_frames,
                          .output_channels = 2,
                          .midi_input_ports = 1})
    {
        engine.set_render_threads(1);
        test::set_midi_inputs(engine, {{.name = "Desk", .remote = true}});
        engine.update(project);
        device.step(64 * block_frames);
    }
    ~Desk() { device.stop(); }
    Desk(const Desk&) = delete;
    Desk& operator=(const Desk&) = delete;
    Desk(Desk&&) = delete;
    Desk& operator=(Desk&&) = delete;

    // Seconds that a block takes in which all knobs move.
    double time_block()
    {
        for (std::size_t knob = 0; knob < knobs; ++knob) {
            const std::size_t control = knob * apart_;
            device.send_midi(0, device.frames_run() + knob,
                             engine::MidiMessage::control_change(
                                 static_cast<std::uint8_t>(control / 128),
                                 static_cast<std::uint8_t>(control % 128),
                                 static_cast<std::uint8_t>((3 * blocks_ + knob) % 128)));
        }
        ++blocks_;
        const auto begin = std::chrono::steady_clock::now();
        device.step(block_frames);
        const std::chrono::duration<double> took = std::chrono::steady_clock::now() - begin;
        moves += engine.controllers().take_moves().size(); // as the window does
        return took.count();
    }

private:
    std::size_t apart_; // from one knob that moves to the next

public:
    engine::Engine engine;
    engine::LoopbackDevice device;
    std::size_t moves = 0;

private:
    std::size_t blocks_ = 0;
};

// Maps each control to a knob of its own, or all of them to the 32.
Cost cost_of(engine::Project& project, const std::vector<engine::ModulationDestination>& controls,
             bool shared, std::size_t rounds, const std::function<void(double)>& done)
{
    const std::size_t apart = shared ? 1 : std::max<std::size_t>(1, controls.size() / knobs);
    Desk without(project, apart);
    for (std::size_t n = 0; n < controls.size(); ++n) {
        const std::size_t knob = shared ? n % knobs : n;
        const bool pan = std::holds_alternative<engine::TrackPanDestination>(controls[n]);
        (void)project.add_controller_mapping(
            {.port = "Desk",
             .control = {.number = static_cast<std::uint8_t>(knob % 128),
                         .channel = static_cast<std::uint8_t>(1 + knob / 128)},
             .destination = controls[n],
             .minimum = pan ? -1.0 : -60.0,
             .maximum = pan ? 1.0 : 0.0,
             .pick_up = engine::PickUpMode::jump});
    }
    Desk with(project, apart);
    const Cost cost = compare(without, with, rounds, done);
    if (with.moves < (shared ? controls.size() : knobs) || without.moves > 0) {
        throw std::runtime_error("the knobs do not move what they are mapped to");
    }
    return cost;
}

} // namespace

Result controller_mappings(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    engine::Project project(folder.path() / "project");
    std::vector<engine::TrackId> returns;
    for (int n = 0; n < 6; ++n) {
        returns.push_back(project.add_return("Return"));
    }
    const std::size_t tracks = options.brief ? 8 : 125;
    // Volume, pan and six Sends of each track.
    std::vector<engine::ModulationDestination> controls;
    for (std::size_t n = 0; n < tracks; ++n) {
        const engine::TrackId track = project.add_audio_track("Track");
        controls.emplace_back(engine::TrackVolumeDestination{track});
        controls.emplace_back(engine::TrackPanDestination{track});
        for (const engine::TrackId to : returns) {
            project.set_send_level(track, to, -18.0);
            controls.emplace_back(engine::SendLevelDestination{track, to});
        }
    }
    const std::size_t rounds = options.brief ? 20 : 20000;
    const Cost cost = cost_of(project, controls, false, rounds,
                              [&](double done) { progress.update(0.5 * done); });
    while (!project.controller_mappings().empty()) {
        project.remove_controller_mapping(project.controller_mappings().back().id);
    }
    const Cost all = cost_of(project, controls, true, rounds,
                             [&](double done) { progress.update(0.5 + 0.5 * done); });
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(2) << cost.more << " % of one core for "
             << controls.size() << " mappings with " << knobs
             << " knobs moved in every block (target: at most " << target_percent
             << " %), " << all.more
             << " % where these move all of the controls; the tracks alone take " << cost.base
             << " %";
    return {.passed = cost.more <= target_percent, .measured = measured.str()};
}

} // namespace evenflow::benchmark
