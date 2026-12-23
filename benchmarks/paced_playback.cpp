// SPDX-License-Identifier: AGPL-3.0-or-later

#include "paced_playback.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/realtime_priority.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <semaphore>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <ctime>
#endif

namespace evenflow::benchmark {

namespace {

using Clock = std::chrono::steady_clock;

constexpr double sample_rate = 48000.0;
constexpr std::uint32_t block_frames = 128;

double milliseconds(Clock::duration time)
{
    return std::chrono::duration<double, std::milli>(time).count();
}

// How long this thread has run on a processor, or nothing where that is not known. Of a late
// block it tells whether the work was slow or the thread was kept from it.
double processor_ms() noexcept
{
#if defined(__linux__)
    timespec time{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0) {
        return static_cast<double>(time.tv_sec) * 1e3 + static_cast<double>(time.tv_nsec) * 1e-6;
    }
#endif
    return 0.0;
}

struct LateBlock {
    double at_s = 0.0; // since the device started
    double took_ms = 0.0;
    double processor_ms = 0.0;
};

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
    // The first few blocks that took longer than they last.
    [[nodiscard]] std::vector<LateBlock> late() const
    {
        return {late_.begin(), late_.begin() + static_cast<std::ptrdiff_t>(late_count_.load())};
    }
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
            const double ran = processor_ms();
            const auto begin = Clock::now();
            engine_.process({.inputs = {}, .outputs = outputs, .frames = block_frames});
            const double took = milliseconds(Clock::now() - begin);
            slowest_ms_ = std::max(slowest_ms_.load(), took);
            if (const std::size_t n = late_count_.load();
                took > milliseconds(block_time) && n < late_.size()) {
                late_[n] = {.at_s = due.count(),
                            .took_ms = took,
                            .processor_ms = processor_ms() - ran};
                late_count_ = n + 1;
            }
            if (std::ranges::any_of(left, [](float sample) { return sample != 0.0F; })) {
                heard_ = true;
            }
        }
    }

    engine::Engine& engine_;
    std::atomic<double> slowest_ms_{0.0};
    std::array<LateBlock, 12> late_;
    std::atomic<std::size_t> late_count_{0}; // how many of them are written
    std::atomic<bool> heard_{false};
    std::atomic<bool> stop_{false};
    bool realtime_ = false; // written before asked_
    std::binary_semaphore asked_{0};
    std::binary_semaphore prepared_{0};
    std::thread thread_;
};

Result play(const engine::Project& project, bool launches, const std::string& what,
            const Options& options, JobProgress& progress, double prepared,
            const std::function<void(engine::Engine&, double)>& meanwhile)
{
    const engine::SceneId scene = project.scenes().front().id;
    engine::Engine engine;
    engine.update(project);
    engine.transport().set_tempo(project.tempo());
    const PacedDevice device(engine);
    const std::size_t threads = engine.render_threads();
    if (!launches) {
        // What the Timeline has where it starts is got ready while it stands.
        std::this_thread::sleep_for(std::chrono::seconds(options.brief ? 0 : 1));
    }
    // Every clip at the next bar, as a Scene launched on stage starts them.
    if (!engine.transport().play()) {
        throw std::runtime_error("the engine did not start the transport");
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (launches && !engine.launch_scene(scene)) {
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
        if (meanwhile) {
            for (int n = 0; n < 10; ++n) {
                meanwhile(engine, std::chrono::duration<double>(Clock::now() - start).count());
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        load = engine.performance().cpu_load();
        highest_load = std::max(highest_load, load);
        progress.update(prepared + (1.0 - prepared) * at / seconds);
    }
    const std::uint64_t dropouts = engine.performance().dropouts();
    const double ahead = engine.performance().load_ahead();
    const engine::BlockTiming slowest = engine.performance().slowest_block();
    if (!device.heard()) {
        throw std::runtime_error("the clips did not play");
    }

    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << dropouts << " dropouts in " << seconds
             << " s of " << what << " on " << threads << " threads (target: none); load "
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
    separator = "; late blocks: ";
    for (const LateBlock& block : device.late()) {
        measured << separator << block.took_ms << " ms at " << block.at_s << " s, "
                 << block.processor_ms << " of it on a processor";
        separator = "; ";
    }
    if (!device.realtime()) {
        measured << "; the audio thread got no real-time priority, so this says little about "
                    "the engine";
    }
    return {.passed = dropouts == 0, .measured = measured.str()};
}

} // namespace

Result play_on_time(const engine::Project& project, const std::string& what,
                    const Options& options, JobProgress& progress, double prepared)
{
    return play(project, true, what, options, progress, prepared, {});
}

Result play_timeline_on_time(const engine::Project& project, const std::string& what,
                             const Options& options, JobProgress& progress, double prepared,
                             const std::function<void(engine::Engine&, double)>& meanwhile)
{
    return play(project, false, what, options, progress, prepared, meanwhile);
}

} // namespace evenflow::benchmark
