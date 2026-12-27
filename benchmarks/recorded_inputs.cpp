// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-14: 32 mono inputs are recorded for ten minutes while half of the tracks of PERF-4 play,
// without a dropout and with not a sample missing.

#include "benchmark.hpp"
#include "paced_device.hpp"
#include "paced_playback.hpp"
#include "projects.hpp"
#include "../tests/support/device.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/disk_sound.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using evenflow::test::set_hardware_inputs;

namespace evenflow::benchmark {

namespace {

struct Counted {
    std::uint64_t frames = 0;
    std::uint64_t holes = 0; // places where the next number is not the next one
};

// Goes through a mono file of floats that was recorded from an input of PacedDevice.
Counted count_in(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    file.seekg(12);
    char id[4]{};
    std::uint32_t bytes = 0;
    while (file.read(id, 4) && file.read(reinterpret_cast<char*>(&bytes), 4)
           && std::memcmp(id, "data", 4) != 0) {
        file.seekg(bytes, std::ios::cur);
    }
    if (!file) {
        throw std::runtime_error("no sound in " + path.string());
    }
    Counted counted;
    std::optional<std::uint32_t> last;
    std::vector<float> samples(1U << 16U);
    for (std::size_t left = bytes / sizeof(float); left > 0;) {
        const std::size_t part = std::min(left, samples.size());
        if (!file.read(reinterpret_cast<char*>(samples.data()),
                       static_cast<std::streamsize>(part * sizeof(float)))) {
            throw std::runtime_error(path.string() + " is shorter than it says");
        }
        for (std::size_t n = 0; n < part; ++n) {
            const auto number = static_cast<std::uint32_t>(
                std::lround(samples[n] * PacedDevice::count_of_full_scale));
            if (last && number != (*last + 1) % PacedDevice::counts_to) {
                ++counted.holes;
            }
            last = number;
        }
        counted.frames += part;
        left -= part;
    }
    return counted;
}

} // namespace

Result recorded_inputs(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    const std::uint32_t count = options.brief ? 3 : 32;
    engine::Engine engine;
    std::vector<engine::HardwareInput> inputs;
    for (std::uint32_t n = 0; n < count; ++n) {
        inputs.push_back({.name = "In " + std::to_string(n + 1), .left = n, .right = {}});
    }
    set_hardware_inputs(engine, inputs);
    // As the app has them: what is recorded is then played from the disk, and is not read whole
    // when the recording ends.
    app::ProjectSession session(
        engine, folder.path() / "project",
        {.cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache"),
         .from_disk = {.reader = std::make_shared<engine::DiskReader>()}});
    std::vector<engine::TrackId> armed;
    (void)session.editor().edit("Set up", [&] {
        engine::Project& project = session.project();
        // On the Timeline, for longer than is recorded: where a Scene plays, what comes in goes
        // into take rows (REC-11).
        lay_out(project, add_grouped_loops(project, folder, options, progress, 32),
                options.brief ? 60 : 400);
        for (const engine::HardwareInput& input : inputs) {
            const engine::TrackId track = armed.emplace_back(project.add_audio_track(input.name));
            project.set_hardware_input(track, input.name);
            project.set_input_monitor(track, engine::InputMonitor::off);
        }
    });
    engine.transport().set_tempo(session.project().tempo());
    for (const engine::TrackId track : armed) {
        engine.recorder().arm(track, true);
    }
    const PacedDevice device(engine, count);
    // As the window does while it is open.
    const auto keep_for = [&](double seconds) {
        const auto end = Clock::now() + std::chrono::duration<double>(seconds);
        while (Clock::now() < end) {
            session.editor().poll();
            session.poll_recordings();
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    };
    app::RecordModel& record = session.recorder();
    // What the Timeline has where it starts is got ready while it stands.
    keep_for(options.brief ? 0.1 : 1.0);
    if (!engine.transport().play()) {
        throw std::runtime_error("the engine did not start");
    }
    const auto wait_until = [&](const char* what, const auto& is_so) {
        for (int wait = 0; wait < 3000 && !is_so(); ++wait) {
            keep_for(0.02);
        }
        if (!is_so()) {
            throw std::runtime_error(what);
        }
    };
    wait_until("the clips did not play", [&] { return device.heard(); });
    record.toggle();
    wait_until("nothing is recorded", [&] { return record.recorded_tracks() >= count; });
    const double seconds = options.brief ? 1.0 : 600.0;
    double highest_load = 0.0;
    const auto start = Clock::now();
    for (double at = 0.0; at < seconds;
         at = std::chrono::duration<double>(Clock::now() - start).count()) {
        keep_for(0.1);
        highest_load = std::max(highest_load, engine.performance().cpu_load());
        progress.update(0.1 + 0.85 * at / seconds);
    }
    (void)engine.transport().stop();
    std::optional<app::RecordModel::Result> result;
    wait_until("the recording did not end", [&] {
        result = result ? result : record.take_result();
        return result.has_value();
    });
    // While the clips are made of it, too.
    keep_for(options.brief ? 0.1 : 5.0);
    const std::uint64_t dropouts = engine.performance().dropouts();

    std::uint64_t least = UINT64_MAX;
    std::uint64_t holes = 0;
    for (const engine::TrackId track : armed) {
        const auto& clips = session.project().track(track).timeline;
        if (clips.size() != 1 || clips.front().clip.audio() == nullptr) {
            throw std::runtime_error("an input is on the Timeline " + std::to_string(clips.size())
                                     + " times: " + result->message);
        }
        const Counted counted = count_in(session.project().folder()
                                         / clips.front().clip.audio()->file);
        least = std::min(least, counted.frames);
        holes += counted.holes;
    }
    const bool whole =
        holes == 0 && static_cast<double>(least) >= seconds * PacedDevice::sample_rate;
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << dropouts << " dropouts and " << holes
             << " holes in " << static_cast<double>(least) / PacedDevice::sample_rate << " s of "
             << count << " inputs (target: none); load at most " << 100.0 * highest_load
             << " %; slowest block " << std::setprecision(2) << device.slowest_ms() << " ms"
             << device.told();
    return {.passed = dropouts == 0 && whole && !result->by_itself, .measured = measured.str()};
}

} // namespace evenflow::benchmark
