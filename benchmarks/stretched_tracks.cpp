// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-1: 64 stereo Audio Tracks, each playing a clip stretched by Rubber
// Band, at 48 kHz and 128 frames, without dropouts. A thread asks the engine
// for each block when a device would, and the engine's own dropout counter
// (RT-4) judges.

#include "benchmark.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime_priority.hpp>
#include <evenflow/engine/stretch.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iomanip>
#include <memory>
#include <semaphore>
#include <sstream>
#include <thread>
#include <utility>

namespace evenflow::benchmark {

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t track_count = 64;
constexpr double sample_rate = 48000.0;
constexpr std::uint32_t block_frames = 128;

double milliseconds(Clock::duration time)
{
    return std::chrono::duration<double, std::milli>(time).count();
}

// What a stereo device does: a thread that calls `engine` for one block every
// `block_frames` frames of real time.
class PacedDevice {
public:
    explicit PacedDevice(engine::Engine& engine) : engine_(engine)
    {
        // The system gives a user only so many threads with real-time priority. This one
        // asks before the engine's, as no block can be on time without it.
        thread_ = std::thread([this] {
            realtime_ = engine::request_realtime_priority(block_time);
            asked_.release();
            prepared_.acquire();
            run();
        });
        asked_.acquire();
        engine_.prepare({.sample_rate = sample_rate,
                         .max_block_frames = block_frames,
                         .output_channels = 2,
                         .realtime = true});
        prepared_.release();
    }
    ~PacedDevice()
    {
        stop_ = true;
        thread_.join();
        engine_.release();
    }
    PacedDevice(const PacedDevice&) = delete;
    PacedDevice& operator=(const PacedDevice&) = delete;
    PacedDevice(PacedDevice&&) = delete;
    PacedDevice& operator=(PacedDevice&&) = delete;

    [[nodiscard]] double slowest_ms() const noexcept { return slowest_ms_.load(); }
    // False if the system refused it real-time priority.
    [[nodiscard]] bool realtime() const noexcept { return realtime_; }
    [[nodiscard]] bool heard() const noexcept { return heard_.load(); }

private:
    static constexpr auto block_time = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::duration<double>(block_frames / sample_rate));

    void run()
    {
        std::vector<float> left(block_frames);
        std::vector<float> right(block_frames);
        float* outputs[] = {left.data(), right.data()};
        const auto start = Clock::now();
        for (std::uint64_t block = 0; !stop_; ++block) {
            const std::chrono::duration<double> due(static_cast<double>(block * block_frames)
                                                    / sample_rate);
            // A block that is late follows at once, but for the rest a thread with
            // real-time priority must take.
            std::this_thread::sleep_until(
                std::max(start + std::chrono::duration_cast<Clock::duration>(due),
                         Clock::now() + engine::realtime_rest.rest));
            const auto begin = Clock::now();
            engine_.process({.inputs = {}, .outputs = outputs, .frames = block_frames});
            slowest_ms_ = std::max(slowest_ms_.load(), milliseconds(Clock::now() - begin));
            if (std::ranges::any_of(left, [](float sample) { return sample != 0.0F; })) {
                heard_ = true;
            }
        }
    }

    engine::Engine& engine_;
    std::atomic<double> slowest_ms_{0.0};
    std::atomic<bool> heard_{false};
    std::atomic<bool> stop_{false};
    bool realtime_ = false; // written before asked_
    std::binary_semaphore asked_{0};
    std::binary_semaphore prepared_{0};
    std::thread thread_;
};

} // namespace

Result stretched_tracks(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    engine::Project project(
        folder.path() / "project", engine::Project::default_scene_count,
        {.cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache")});
    const engine::SceneId scene = project.scenes().front().id;
    const std::size_t tracks = options.brief ? 4 : track_count;
    for (std::size_t t = 0; t < tracks; ++t) {
        // Loops of 4 bars, every one at a tempo of its own, around the
        // Project's 120 BPM; half of them at 44.1 kHz.
        const double bpm = 90.5 + static_cast<double>(t);
        const auto file = folder.path() / ("loop" + std::to_string(t) + ".wav");
        test::write_file(file, loop_file(t % 2 == 0 ? 48000 : 44100, bpm, 16,
                                         static_cast<unsigned>(t)));
        const engine::TrackId track = project.add_audio_track("Loop");
        project.set_track_volume(track, -24.0);
        (void)project.import_audio_clip(track, 0, file, true);
        project.set_clip_stretch_mode(track, 0, engine::StretchMode::high_quality);
        progress.update(0.2 * static_cast<double>(t) / static_cast<double>(tracks));
    }

    engine::Engine engine;
    engine.update(project);
    engine.transport().set_tempo(project.tempo());
    const PacedDevice device(engine);
    const std::size_t threads = engine.render_threads();
    // Every clip at the next bar, as a Scene launched on stage starts them.
    if (!engine.transport().play()) {
        throw std::runtime_error("the engine did not start the transport");
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (!engine.launch_scene(scene)) {
        throw std::runtime_error("the engine took no launch");
    }
    // A Debug build can take far longer than the bar lasts to render it.
    for (int wait = 0; wait < 6000 && !device.heard(); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const double seconds = options.brief ? 0.5 : 60.0;
    double load = 0.0;
    double highest_load = 0.0;
    const auto start = Clock::now();
    for (double at = 0.0; at < seconds;
         at = std::chrono::duration<double>(Clock::now() - start).count()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        load = engine.performance().cpu_load();
        highest_load = std::max(highest_load, load);
        progress.update(0.2 + 0.8 * at / seconds);
    }
    const std::uint64_t dropouts = engine.performance().dropouts();
    const double ahead = engine.performance().load_ahead();
    const engine::BlockTiming slowest = engine.performance().slowest_block();
    if (!device.heard()) {
        throw std::runtime_error("the clips did not play");
    }

    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << dropouts << " dropouts in " << seconds
             << " s of " << tracks << " tracks on " << threads << " threads (target: none); load "
             << 100.0 * load << " %, at most " << 100.0 * highest_load << " %, "
             << 100.0 * ahead << " % ahead between blocks; slowest block "
             << std::setprecision(2) << device.slowest_ms() << " of "
             << 1000.0 * block_frames / sample_rate << " ms";
    measured << " (";
    const char* separator = "";
    for (const auto& [phase, name] :
         {std::pair{engine::BlockPhase::modulation, "modulation"},
          std::pair{engine::BlockPhase::tracks, "its own tracks"},
          std::pair{engine::BlockPhase::threads, "waiting for other threads"},
          std::pair{engine::BlockPhase::plugins, "plugins"},
          std::pair{engine::BlockPhase::main, "Main"},
          std::pair{engine::BlockPhase::rest, "the rest"}}) {
        measured << separator << name << ' ' << 1000.0 * slowest.in(phase);
        separator = ", ";
    }
    measured << ")";
    if (!device.realtime()) {
        measured << "; the audio thread got no real-time priority, so this says little about "
                    "the engine";
    }
    return {.passed = dropouts == 0, .measured = measured.str()};
}

} // namespace evenflow::benchmark
