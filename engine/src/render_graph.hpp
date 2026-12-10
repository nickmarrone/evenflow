// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The render graph: what the audio thread plays, compiled from the Project on
// the UI thread and handed over whole (ADR 0007, RT-2). Its structure (the
// tracks and their clips) never changes once compiled; the audio thread keeps
// each track's playback state in it, and carries that state over by id when
// a newer graph replaces it.
//
// Launch quantization is resolved when compiling: each clip carries the
// distance between its launch boundaries in ticks, and the graph the one for
// stopping a track, so the audio thread only counts ticks.

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace evenflow::engine {

// How a clip plays (AUD-40..46), in frames of the audio it plays.
struct ClipSettings {
    std::size_t start = 0; // the first frame that plays
    std::size_t end = 0;   // the frame after the last one that plays
    double gain = 1.0;     // linear
    bool declick = true;
    friend bool operator==(const ClipSettings&, const ClipSettings&) noexcept = default;
};

// A clip a track can play.
struct ClipNode {
    ClipId id{};
    // Keeps the samples alive for as long as any graph holding them does.
    std::shared_ptr<const AudioData> audio;
    ClipSettings settings;
    // An inactive clip does not play when launched (AUD-46).
    bool active = true;
    // Ticks between the boundaries a launch waits for: the clip's own launch
    // quantization or else the Project's (TR-11); 0 for at once.
    Tick launch_step = 0;
};

// One clip sounding on a track.
struct Voice {
    const AudioData* audio = nullptr; // nullptr: silent
    ClipId clip{};
    std::size_t position = 0;    // the next frame of `audio` to play
    std::size_t fade_length = 0; // 0: not fading out
    std::size_t fade_left = 0;   // while fading: frames until silent
    // The part of the audio that plays, and the declick fades at its edges
    // (AUD-40, AUD-44): in frames, 0 where the edge is the file's own.
    std::size_t start = 0;
    std::size_t end = 0;
    std::size_t fade_in = 0;
    std::size_t fade_out = 0;
    // The clip's gain, moving to gain_target over gain_left frames so that a
    // change never steps (AUD-48).
    double gain = 1.0;
    double gain_target = 1.0;
    double gain_step = 0.0;
    std::size_t gain_left = 0;

    // The declick fades' own gain at `frame`.
    [[nodiscard]] double edge_gain(std::size_t frame) const noexcept EVENFLOW_REALTIME;
    // Moves the gain to `target` over `frames` frames.
    void set_gain_target(double target, std::size_t frames) noexcept EVENFLOW_REALTIME;
};

// A launch or stop waiting for its quantization boundary (TR-12).
struct PendingAction {
    enum class Kind : std::uint8_t { none, launch, stop };
    Kind kind = Kind::none;
    Tick tick = 0; // the boundary: it takes effect on the first sample at or after it
    // For a launch: the clip, whose audio the graph holding the player keeps.
    ClipId clip{};
    const AudioData* audio = nullptr;
    ClipSettings settings;
};

// What one track plays: at most one clip at a time (GRID-2), plus clips that
// were stopped, replaced or removed and are fading out (RT-2). Every fade
// lasts exactly the fade length it was started with, so a voice that began
// fading is silent that many frames later.
//
// A launch or stop may wait for a boundary as a pending action; the track
// has at most one, and a newer launch or stop replaces it (GRID-5). It takes
// effect on the exact sample of its boundary, inside a block.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class TrackPlayer {
public:
    // At once: plays `clip` from its first frame, and the clip playing until
    // now fades out. Drops the pending action.
    void launch(const ClipNode& clip, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // At once: fades out the clip playing, if any. Drops the pending action.
    void stop(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Launches or stops at the first sample at or after tick `boundary`, in
    // place of the pending action.
    void launch_at(const ClipNode& clip, Tick boundary) noexcept EVENFLOW_REALTIME;
    void stop_at(Tick boundary) noexcept EVENFLOW_REALTIME;
    // Fades out every voice whose clip is not among `clips` with the same
    // audio, and drops a pending launch of such a clip: what an edit removed.
    // A clip that is still there but inactive fades out the same way; for the
    // others, the playing one and a pending launch take up the clip's new
    // settings: its gain moves over fade_frames, its end moves (fading out if
    // it now lies behind the position), without a step in the sound (AUD-48).
    void keep_only(std::span<const ClipNode> clips, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;

    // Before rendering a block: finds where in it the pending action's
    // boundary falls, if it does.
    void begin_block(const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // Adds the next `frames` frames of every voice to `left` and `right`,
    // carrying out the pending action on its sample. A block may be rendered
    // in several calls.
    void render(double* left, double* right, std::size_t frames,
                std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

    // The clip playing (not fading out); audio is nullptr if none.
    [[nodiscard]] const Voice& playing() const noexcept { return playing_; }
    [[nodiscard]] const PendingAction& pending() const noexcept { return pending_; }

private:
    static constexpr std::size_t not_due = static_cast<std::size_t>(-1);

    void start(ClipId clip, const AudioData* audio, const ClipSettings& settings,
               std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    void update_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    void fade_out_playing(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    void render_voices(double* left, double* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME;

    Voice playing_;
    std::array<Voice, 3> fading_{};
    PendingAction pending_;
    // Frames from here until the pending action takes effect, or not_due if
    // not in the block being rendered.
    std::size_t due_in_ = not_due;
};

struct TrackNode {
    TrackId id{};
    std::vector<ClipNode> clips;
    TrackPlayer player;
    // Published by the audio thread after each block, for the UI: the id of
    // the clip playing (0 for none; Project ids start at 1), its position,
    // and the id of the clip waiting to launch (0 for none).
    std::atomic<std::uint64_t> published_clip{0};
    std::atomic<std::size_t> published_position{0};
    std::atomic<std::uint64_t> published_pending{0};
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert(std::atomic<std::size_t>::is_always_lock_free);
};

// Gives the audio a clip plays: the clip's own, or a copy converted to the
// device's sample rate (AUD-5).
using AudioSelector =
    std::function<std::shared_ptr<const AudioData>(const std::shared_ptr<const AudioData>&)>;

class RenderGraph {
public:
    // Compiles the Project's tracks and clips; each clip plays the audio
    // `select` returns for its own. UI thread; allocates.
    RenderGraph(const Project& project, const AudioSelector& select);

    [[nodiscard]] std::span<TrackNode> tracks() noexcept { return tracks_; }
    // The Project's time signature when compiled (TR-5).
    [[nodiscard]] const TimeSignature& time_signature() const noexcept { return time_signature_; }
    // Ticks between the boundaries a track's stop control waits for: the
    // Project's launch quantization (GRID-3); 0 for at once.
    [[nodiscard]] Tick stop_step() const noexcept { return stop_step_; }
    [[nodiscard]] TrackNode* find(TrackId id) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] const TrackNode* find(TrackId id) const noexcept EVENFLOW_REALTIME;

    // Audio thread, as this graph replaces `previous`: each track found in
    // both takes over its playback from `previous` and fades out the clips no
    // longer on it; every track of `previous` not here (a removed track) fades
    // out where it is, and the audio thread keeps rendering `previous` until
    // it is silent.
    void take_over_from(RenderGraph& previous, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;

private:
    // Sized once at compile time: TrackNode holds atomics, so it never moves.
    std::vector<TrackNode> tracks_;
    TimeSignature time_signature_;
    Tick stop_step_ = 0;
};

} // namespace evenflow::engine
