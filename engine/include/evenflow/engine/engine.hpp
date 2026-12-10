// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/transport.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace evenflow::engine {

class RenderGraph;

// A launch or stop on its way from the UI thread to the audio thread (used
// inside Engine).
struct ClipCommand {
    enum class Kind : std::uint8_t { launch, stop };
    Kind kind = Kind::launch;
    TrackId track{};
    ClipId clip{};
};

// What a track is playing, as the audio thread last reported it.
struct TrackPlayback {
    // The clip playing, if any (a clip fading out after a stop is not).
    std::optional<ClipId> clip;
    // Frames of the clip played so far.
    std::size_t position = 0;
};

// The engine: everything that makes sound, driven block by block by an audio
// device (or the offline renderer) through the AudioCallback interface.
//
// It owns the Project's transport (TR-1), which advances with every block,
// and plays the Project's clips from a render graph (ADR 0007): the UI thread
// compiles the Project with update() after every edit and hands the graph
// over; the audio thread swaps it in at the start of its next block, carrying
// each track's playback over, and hands the graph it replaced back to be
// freed on the UI thread by reclaim(). Launch and stop are commands through a
// lock-free queue, applied at the start of the next block (launch
// quantization comes with #15). The tracks sum into Main, on the first two
// outputs, in 64-bit accumulators (SIG-4); with nothing playing every block is
// exact digital silence (SIG-3).
//
// A clip whose file is at another sample rate than the device's plays from a
// copy converted to the device rate with high-quality interpolation (AUD-5),
// made on the UI thread in update() (and again in prepare() if the rate
// changed), never on the audio thread. The copy is kept for as long as the
// Project holds the clip.
//
// Edits never click (RT-2): a clip that is removed, replaced, or stopped
// fades out over fade_seconds; clips an edit leaves alone play on unchanged.
//
// The UI-thread functions (update, launch_clip, stop_track, reclaim,
// playback) must be called from one thread at a time, normally the UI thread.
// The device must be stopped before the engine is destroyed.
class Engine final : public AudioCallback {
public:
    // How long a removed, replaced or stopped clip takes to fade out: a few
    // milliseconds (RT-2; proposed).
    static constexpr double fade_seconds = 0.004;

    Engine() = default;
    ~Engine() override;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    Engine(Engine&&) = delete;
    Engine& operator=(Engine&&) = delete;

    // Throws std::invalid_argument unless format.sample_rate rounds to a whole
    // number of samples a second that fits in 32 bits: the transport's exact
    // time keeping needs one, and every supported rate is (IO-3). If the rate
    // differs from the one the last update() compiled for, the Project is
    // compiled again for the new rate (so call it from the UI thread, not
    // while update() runs).
    void prepare(const AudioFormat& format) override;
    void process(const AudioBlock& block) noexcept EVENFLOW_REALTIME override;
    void release() noexcept override;

    // The transport, for the UI to send commands to and read the state of.
    [[nodiscard]] Transport& transport() noexcept { return transport_; }

    // ---- UI thread ----------------------------------------------------------

    // Compiles `project` into a new render graph and hands it to the audio
    // thread, which plays it from the start of its next block (RT-2). A graph
    // handed over earlier and not yet taken is dropped. Allocates.
    void update(const Project& project);

    // Launches `clip` on `track` at the start of the next block, replacing the
    // clip the track was playing (GRID-2, GRID-3). A launch while the
    // transport is stopped starts it (TR-3). Ignored if the track, as last
    // handed over by update(), does not hold the clip. Returns false if too
    // many commands are already waiting (nothing is sent).
    bool launch_clip(TrackId track, ClipId clip) noexcept;

    // Stops the clip `track` is playing at the start of the next block
    // (GRID-3). Returns false if too many commands are waiting.
    bool stop_track(TrackId track) noexcept;

    // Frees the graphs the audio thread has finished with, and with them the
    // audio of clips no longer in the Project. update() calls it too; call it
    // regularly, as from a UI timer, so memory is not held after edits.
    void reclaim() noexcept;

    // What `track` is playing, as of the last block.
    [[nodiscard]] TrackPlayback playback(TrackId track) const noexcept;

    // Problems that need the user (UI-22), oldest first. Only the audio thread
    // posts them; call this from one consumer thread only, normally the UI.
    [[nodiscard]] std::optional<Problem> pop_problem() noexcept { return problems_.try_pop(); }

    // How many problems were lost because the UI had not drained the queue.
    [[nodiscard]] std::uint64_t dropped_problems() const noexcept
    {
        return dropped_problems_.load(std::memory_order_relaxed);
    }

    // Asks the audio thread to post one ProblemKind::test problem, to check the
    // path from the engine to the status area. Any thread, real-time safe.
    void request_test_problem() noexcept
    {
        test_problem_requested_.store(true, std::memory_order_release);
    }

private:
    // A graph replaced by a newer one, still rendered until every fade it
    // may hold is over.
    struct Retiring {
        RenderGraph* graph = nullptr;
        std::size_t frames_left = 0;
    };

    // UI thread. Compiles `project` for the device rate and hands it over.
    void compile(const Project& project);
    // UI thread. The audio a clip holding `audio` plays at the device rate.
    std::shared_ptr<const AudioData> at_device_rate(const std::shared_ptr<const AudioData>& audio);

    // Audio thread only.
    void post_problem(const Problem& problem) noexcept EVENFLOW_REALTIME;
    void take_pending_graph() noexcept EVENFLOW_REALTIME;
    void apply_commands(bool playing) noexcept EVENFLOW_REALTIME;
    void apply(const ClipCommand& command) noexcept EVENFLOW_REALTIME;
    void render(std::size_t frames) noexcept EVENFLOW_REALTIME;

    static constexpr std::size_t problem_capacity = 256;
    static constexpr std::size_t command_capacity = 256;
    static constexpr std::size_t retiring_capacity = 8;

    Transport transport_;
    SpscQueue<Problem, problem_capacity> problems_;
    std::atomic<std::uint64_t> dropped_problems_{0};
    std::atomic<bool> test_problem_requested_{false};

    // UI thread to audio thread.
    std::atomic<RenderGraph*> pending_{nullptr};
    SpscQueue<ClipCommand, command_capacity> commands_;

    // UI thread only: what update() last compiled, to compile it again if the
    // device's rate changes, and the converted audio made for it.
    struct Converted {
        std::shared_ptr<const AudioData> source; // keeps the key's address unique
        std::shared_ptr<const AudioData> audio;
        bool used = false;
    };
    std::optional<Project> compiled_project_;
    std::uint32_t device_rate_ = 0; // 0 until prepare()
    std::vector<Converted> converted_;

    // Audio thread to UI thread.
    SpscQueue<RenderGraph*, 32> retired_;
    std::atomic<RenderGraph*> adopted_{nullptr}; // the graph the audio thread plays

    // Audio thread only (and prepare(), while no block is processed).
    RenderGraph* current_ = nullptr;
    std::array<Retiring, retiring_capacity> retiring_{};
    // Launches that arrived in a block where the transport was stopped, kept
    // for one block: the transport's play sent with them may come one block
    // later (see launch_clip()).
    std::array<ClipCommand, command_capacity> deferred_{};
    std::size_t deferred_count_ = 0;
    std::size_t fade_frames_ = 1;
    std::vector<double> left_;
    std::vector<double> right_;
};

} // namespace evenflow::engine
