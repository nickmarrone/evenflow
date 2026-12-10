// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The render graph: what the audio thread plays, compiled from the Project on
// the UI thread and handed over whole (ADR 0007, RT-2). Its structure (the
// tracks and their clips) never changes once compiled; the audio thread keeps
// each track's playback state in it, and carries that state over by id when
// a newer graph replaces it.

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace evenflow::engine {

// A clip a track can play.
struct ClipNode {
    ClipId id{};
    // Keeps the samples alive for as long as any graph holding them does.
    std::shared_ptr<const AudioData> audio;
};

// One clip sounding on a track.
struct Voice {
    const AudioData* audio = nullptr; // nullptr: silent
    ClipId clip{};
    std::size_t position = 0;    // the next frame of `audio` to play
    std::size_t fade_length = 0; // 0: not fading out
    std::size_t fade_left = 0;   // while fading: frames until silent
};

// What one track plays: at most one clip at a time (GRID-2), plus clips that
// were stopped, replaced or removed and are fading out (RT-2). Every fade
// lasts exactly the fade length it was started with, so a voice that began
// fading is silent that many frames later.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class TrackPlayer {
public:
    // Plays `clip` from its first frame; the clip playing until now fades out.
    void launch(const ClipNode& clip, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Fades out the clip playing, if any.
    void stop(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Fades out every voice whose clip is not among `clips` with the same
    // audio: what an edit removed.
    void keep_only(std::span<const ClipNode> clips, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    // Adds the next `frames` frames of every voice to `left` and `right`.
    void render(double* left, double* right, std::size_t frames) noexcept EVENFLOW_REALTIME;

    // The clip playing (not fading out); audio is nullptr if none.
    [[nodiscard]] const Voice& playing() const noexcept { return playing_; }

private:
    Voice playing_;
    std::array<Voice, 3> fading_{};
};

struct TrackNode {
    TrackId id{};
    std::vector<ClipNode> clips;
    TrackPlayer player;
    // Published by the audio thread after each block, for the UI: the id of
    // the clip playing (0 for none; Project ids start at 1) and its position.
    std::atomic<std::uint64_t> published_clip{0};
    std::atomic<std::size_t> published_position{0};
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
};

} // namespace evenflow::engine
