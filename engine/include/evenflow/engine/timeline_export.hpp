// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_file_writer.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/project.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace evenflow::engine {

// One file: Main's (EXP-5), or what a track sends on after its strip (EXP-4), or puts into it.
struct ExportFile {
    std::filesystem::path path;
    std::optional<TrackId> track = {}; // none for Main
    bool before_strip = false;         // of a track
};

struct ExportSettings {
    std::vector<ExportFile> files;
    // The part of the Timeline, `to` after `from`.
    Tick from = 0;
    Tick to = 0;
    // How long rendering goes on after `to` at most, in seconds, with nothing new played: until
    // all files are below -90 dBFS for a second (EXP-9). None: the files end there.
    std::optional<double> tail = {};
    // The files are to be played round and round: what still sounds at their end is in their
    // beginning, and `tail` does not count (EXP-10).
    bool as_loop = false;
    AudioFileFormat format = {};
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

// All tracks for an export: every track and Group that is in no Group, and every Return, in the
// Project's order; with `inside_groups` those in Groups too (EXP-4).
[[nodiscard]] std::vector<TrackId> tracks_to_export(const Project& project, bool inside_groups);

// Renders the Timeline into stereo files, in one pass: what Main and the
// tracks put out when it plays from `from`, with nothing held and no Clip of the Grid (EXP-2),
// without the latency that is compensated (EXP-3).
//
// It has an Engine and Sandboxes of its own, on a thread of its own, so that nothing of it is
// heard and what plays the Project is as it was (EXP-12). Until they are complete, the files have
// other names (EXP-11).
//
// Made and asked by one thread, never the audio thread.
class TimelineExport {
public:
    enum class State : std::uint8_t { loading, rendering, done, cancelled, failed };

    // Begins. Throws std::invalid_argument without a file, a range, a rate or a block, and for
    // a loop that is shorter than one can be (LoopRange::valid()).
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
    // How much of it is rendered, from 0 to 1, without the tail.
    [[nodiscard]] double progress() const noexcept
    {
        return progress_.load(std::memory_order_relaxed);
    }
    // What became of each file, in their order, once it is done.
    struct Written {
        std::uint64_t clipped = 0; // samples cut off at 0 dBFS (EXP-8)
        float peak = 0.0F;         // 1 is 0 dBFS
        std::uint64_t frames = 0;
    };
    [[nodiscard]] const std::vector<Written>& written() const noexcept { return written_; }
    // Why it failed, for the user, once it has.
    [[nodiscard]] const std::string& failure() const noexcept { return failure_; }

private:
    void run() noexcept;
    [[nodiscard]] State render();
    [[nodiscard]] std::string names_of(const std::vector<DeviceId>& devices) const;

    Project project_;
    ExportSettings settings_;
    // The thread's until state_ says that it has ended.
    std::string failure_;
    std::vector<Written> written_;
    std::atomic<bool> cancelled_{false};
    std::atomic<double> progress_{0.0};
    std::atomic<State> state_{State::loading};
    std::thread thread_; // last, so everything above exists before it starts
};

} // namespace evenflow::engine
