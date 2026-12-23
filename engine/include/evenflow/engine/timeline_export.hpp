// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/project.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace evenflow::engine {

struct ExportSettings {
    std::filesystem::path file;
    // The part of the Timeline, `to` after `from`.
    Tick from = 0;
    Tick to = 0;
    std::uint32_t sample_rate = 48'000;
    // As long as the device's blocks, which is what a loop of Sends takes (EXP-13).
    std::uint32_t block_frames = 512;
    std::size_t render_threads = 0; // Engine::set_render_threads()
    // The outputs the tracks may go to instead of Main; their channels do not matter.
    std::vector<HardwareOutput> hardware = {};
    // The plugins as they are now: those without a state here have that of their file.
    PluginHosting hosting = {};
    std::map<DeviceId, PluginStates> plugin_states = {};
    // How long a plugin may take over a block (EXP-14).
    std::chrono::nanoseconds plugin_limit = std::chrono::seconds(10);
};

// Renders the Timeline into a stereo WAV file of 32-bit floats: what Main puts out when it
// plays from `from`, with nothing held and no Clip of the Grid (EXP-2), without the latency
// that is compensated (EXP-3).
//
// It has an Engine and Sandboxes of its own, on a thread of its own, so that nothing of it is
// heard and what plays the Project is as it was (EXP-12). Until it is complete, the file has
// another name (EXP-11).
//
// Made and asked by one thread, never the audio thread.
class TimelineExport {
public:
    enum class State : std::uint8_t { loading, rendering, done, cancelled, failed };

    // Begins. Throws std::invalid_argument without a range, a rate or a block.
    TimelineExport(Project project, ExportSettings settings);
    // Cancels it if it still runs, and waits for its end.
    ~TimelineExport();
    TimelineExport(const TimelineExport&) = delete;
    TimelineExport& operator=(const TimelineExport&) = delete;
    TimelineExport(TimelineExport&&) = delete;
    TimelineExport& operator=(TimelineExport&&) = delete;

    // Ends it soon, at the latest when a plugin it waits for has had its time.
    void cancel() noexcept { cancelled_.store(true, std::memory_order_relaxed); }

    [[nodiscard]] State state() const noexcept { return state_.load(std::memory_order_acquire); }
    [[nodiscard]] bool running() const noexcept
    {
        return state() == State::loading || state() == State::rendering;
    }
    // How much of it is rendered, from 0 to 1.
    [[nodiscard]] double progress() const noexcept
    {
        return progress_.load(std::memory_order_relaxed);
    }
    // Why it failed, for the user, once it has.
    [[nodiscard]] const std::string& failure() const noexcept { return failure_; }

private:
    void run() noexcept;
    [[nodiscard]] State render();
    [[nodiscard]] std::string names_of(const std::vector<DeviceId>& devices) const;

    Project project_;
    ExportSettings settings_;
    std::string failure_; // the thread's until state_ says failed
    std::atomic<bool> cancelled_{false};
    std::atomic<double> progress_{0.0};
    std::atomic<State> state_{State::loading};
    std::thread thread_; // last, so everything above exists before it starts
};

} // namespace evenflow::engine
