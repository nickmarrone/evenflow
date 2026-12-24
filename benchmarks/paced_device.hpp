// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/realtime_priority.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <semaphore>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <ctime>
#include <sys/resource.h>
#endif

namespace evenflow::benchmark {

using Clock = std::chrono::steady_clock;

inline double milliseconds(Clock::duration time)
{
    return std::chrono::duration<double, std::milli>(time).count();
}

// How long this thread has run on a processor, or nothing where that is not known. Of a late
// block it tells whether the work was slow or the thread was kept from it.
inline double processor_ms() noexcept
{
#if defined(__linux__)
    timespec time{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0) {
        return static_cast<double>(time.tv_sec) * 1e3 + static_cast<double>(time.tv_nsec) * 1e-6;
    }
#endif
    return 0.0;
}

// What this thread was kept by so far: memory that was not there (also: that came from the
// disk), waits, and other threads that took its processor.
struct Hindrances {
    long faults = 0;
    long from_disk = 0;
    long waits = 0;
    long interruptions = 0;
};

inline Hindrances hindrances() noexcept
{
#if defined(__linux__)
    rusage use{};
    if (getrusage(RUSAGE_THREAD, &use) == 0) {
        return {.faults = use.ru_minflt,
                .from_disk = use.ru_majflt,
                .waits = use.ru_nvcsw,
                .interruptions = use.ru_nivcsw};
    }
#endif
    return {};
}

struct LateBlock {
    double at_s = 0.0; // since the device started
    double took_ms = 0.0;
    double processor_ms = 0.0;
    Hindrances by{};
};

// What a stereo device does: a thread that calls `engine` for one block every
// `block_frames` frames of real time. Its inputs count the frames, each from another number on,
// so that a recording of one tells of every sample whether the next one follows.
class PacedDevice {
public:
    static constexpr double sample_rate = 48000.0;
    static constexpr std::uint32_t block_frames = 128;
    // An input counts to this and begins again.
    static constexpr std::uint32_t counts_to = 1U << 22U;
    static constexpr float count_of_full_scale = 1U << 23U; // each number is exact

    explicit PacedDevice(engine::Engine& engine, std::uint32_t inputs = 0)
        : engine_(engine), inputs_(inputs)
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
                         .input_channels = inputs,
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
    // What there is to say of late blocks and of the thread, after what was measured.
    [[nodiscard]] std::string told() const
    {
        std::ostringstream text;
        text << std::fixed << std::setprecision(2);
        const char* separator = "; late blocks: ";
        for (const LateBlock& block : late()) {
            text << separator << block.took_ms << " ms at " << block.at_s << " s, "
                 << block.processor_ms << " of it on a processor, "
                 << block.by.faults << " page faults, " << block.by.from_disk << " from the disk, "
                 << block.by.waits << " waits, " << block.by.interruptions << " interruptions";
            separator = "; ";
        }
        if (!realtime()) {
            text << "; the audio thread got no real-time priority, so this says little about "
                    "the engine";
        }
        return text.str();
    }

private:
    static constexpr auto block_time = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::duration<double>(block_frames / sample_rate));

    void run()
    {
        std::vector<float> left(block_frames);
        std::vector<float> right(block_frames);
        float* outputs[] = {left.data(), right.data()};
        std::vector<std::vector<float>> sounds(inputs_, std::vector<float>(block_frames));
        std::vector<const float*> inputs;
        for (const std::vector<float>& sound : sounds) {
            inputs.push_back(sound.data());
        }
        const auto start = Clock::now();
        for (std::uint64_t block = 0; !stop_; ++block) {
            const std::chrono::duration<double> due(static_cast<double>(block * block_frames)
                                                    / sample_rate);
            // A block that is late follows at once, but for the rest a thread with
            // real-time priority must take.
            std::this_thread::sleep_until(
                std::max(start + std::chrono::duration_cast<Clock::duration>(due),
                         Clock::now() + engine::realtime_rest.rest));
            for (std::size_t c = 0; c < sounds.size(); ++c) {
                for (std::size_t n = 0; n < block_frames; ++n) {
                    const std::uint64_t count = block * block_frames + n + c * 100'000;
                    sounds[c][n] =
                        static_cast<float>(count % counts_to) / count_of_full_scale;
                }
            }
            const Hindrances had = hindrances();
            const double ran = processor_ms();
            const auto begin = Clock::now();
            engine_.process({.inputs = inputs, .outputs = outputs, .frames = block_frames});
            const double took = milliseconds(Clock::now() - begin);
            slowest_ms_ = std::max(slowest_ms_.load(), took);
            if (const std::size_t n = late_count_.load();
                took > milliseconds(block_time) && n < late_.size()) {
                const double processor = processor_ms() - ran;
                const Hindrances now = hindrances();
                late_[n] = {.at_s = due.count(),
                            .took_ms = took,
                            .processor_ms = processor,
                            .by = {.faults = now.faults - had.faults,
                                   .from_disk = now.from_disk - had.from_disk,
                                   .waits = now.waits - had.waits,
                                   .interruptions = now.interruptions - had.interruptions}};
                late_count_ = n + 1;
            }
            if (std::ranges::any_of(left, [](float sample) { return sample != 0.0F; })) {
                heard_ = true;
            }
        }
    }

    engine::Engine& engine_;
    std::uint32_t inputs_;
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

} // namespace evenflow::benchmark
