// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What an Audio Track plays: its clips as compiled, the voices that sound them
// (AUD-10, AUD-40..48), and the fades between one and the next (RT-2).

#include "stretch_engine.hpp"

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/transport.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace evenflow::engine {

// How a stretched clip plays (AUD-10, AUD-30): where each moment of the clip
// falls in the audio, and the part of the clip that plays, in ticks.
// Immutable once compiled; the graph's ClipNode owns it, and the voices
// playing it point to it.
struct StretchPlan {
    // High quality: the track's stretchers, which its voices play through.
    // Null for Repitch.
    std::shared_ptr<StretcherPool> stretchers;
    AnchorMap map;
    double start_tick = 0.0;
    double end_tick = 0.0; // without a loop, where the clip stops
    bool loop = false;
    double loop_start_tick = 0.0;
    double loop_end_tick = 0.0; // after loop_start_tick
    // High quality: the factor the pitch is moved by (AUD-43), exactly 1
    // where there is no transposition. The stretchers are made for it.
    double pitch_scale = 1.0;

    // Whether a clip in the middle of playing plays the same audio at the same
    // ticks under either plan (but for an end marker it has yet to reach).
    [[nodiscard]] bool plays_as(const StretchPlan& other) const noexcept EVENFLOW_REALTIME
    {
        return map == other.map && loop == other.loop
               && (!loop
                   || (loop_start_tick == other.loop_start_tick
                       && loop_end_tick == other.loop_end_tick));
    }
};

// How a clip plays (AUD-40..46), in frames of the audio it plays.
struct ClipSettings {
    std::size_t start = 0; // the first frame that plays
    std::size_t end = 0;   // the frame after the last one that plays
    double gain = 1.0;     // linear
    bool declick = true;
    // Not null: the clip is stretched and plays by this plan; `start`, `end`
    // and `declick` then do not apply.
    const StretchPlan* stretch = nullptr;
    friend bool operator==(const ClipSettings&, const ClipSettings&) noexcept = default;
};

// A clip a track can play.
struct ClipNode {
    ClipId id{};
    // Keeps the samples alive for as long as any graph holding them does.
    std::shared_ptr<const AudioData> audio;
    ClipSettings settings;
    // What settings.stretch points to, if the clip is stretched.
    std::shared_ptr<const StretchPlan> plan;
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
    // A stretched voice (not null): where it is in the clip, in ticks, and the
    // segment of the Anchors it was last in. `position` then follows the audio
    // frame it plays.
    const StretchPlan* plan = nullptr;
    // The voice is at tick + elapsed * rate (render_stretched()).
    double tick = 0.0;
    double rate = 0.0;
    std::size_t elapsed = 0;
    std::size_t anchor_hint = 0;
    // A stretched voice in High quality (high_quality_voice.hpp): its
    // stretcher, and where it is feeding it from. `tick` then does not wrap
    // round the loop; the feeding position counts the loop passes in
    // feed_offset.
    Stretcher* stretcher = nullptr;
    std::int64_t feed_frame = 0; // the next frame of `audio` to feed
    double feed_tick = 0.0;      // its tick in the clip, plus feed_offset
    double feed_offset = 0.0;
    double ratio = 0.0;          // output frames per input frame; 0 until primed
    std::size_t trim = 0;        // output frames still to drop (the start delay)
    bool lead_with_audio = false;
    // A stretched voice, in either mode, that runs at exactly its own speed
    // plays its source directly, whole frame by whole frame, so it is
    // bit-identical to the file (AUD-32). Moving in or out of that takes the
    // fade length, a frame at a time: `direct` counts how far it has come,
    // from 0 (the Stretch mode's sound alone) to the fade length (the
    // source's alone), so a tempo that passes through the clip's own
    // crossfades, along half a cosine, rather than steps (AUD-33). Direct
    // play reads the source `direct_phase` frames before the voice's
    // position: the fraction of a frame the position had when direct play
    // began, so that at its own speed it lands on whole frames, and once the
    // speed changes it moves on smoothly from there. Set on the voice's first render (start_direct()).
    std::size_t direct = 0;
    double direct_phase = 0.0;

    // The declick fades' own gain at `frame`.
    [[nodiscard]] double edge_gain(std::size_t frame) const noexcept EVENFLOW_REALTIME;
    // Moves the gain to `target` over `frames` frames.
    void set_gain_target(double target, std::size_t frames) noexcept EVENFLOW_REALTIME;
    // On the voice's first render, at fractional frame `frame` of its source:
    // direct play from the start if `own_speed`, else none.
    void start_direct(bool own_speed, double frame, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    // For each frame the voice plays, at fractional frame `frame` of its
    // source: moves `direct` one frame towards direct play if `own_speed`,
    // else away from it. Returns the source's share of the sound, exactly 0
    // or 1 at either end, and sets `read` to where to read the source (a whole
    // frame while the share is 1).
    double follow_speed(bool own_speed, double frame, std::size_t fade_frames,
                        double& read) noexcept EVENFLOW_REALTIME;
};

// One sample of `data` (`size` frames long) at fractional frame `position`,
// by cubic interpolation through the four frames around it (Catmull-Rom):
// exact on a straight line, and on a whole frame it returns that frame. Frames
// beyond the data's ends count as the end frame, so the interpolation never
// rings past them; positions outside the data are silent.
[[nodiscard]] double interpolate(const float* data, std::ptrdiff_t size, double position) noexcept
    EVENFLOW_REALTIME;

// Whether a stretched clip whose Anchors last `frames_per_tick` frames a tick
// where it is runs at exactly its own speed at the Transport's
// `ticks_per_frame` (AUD-32): to within a billionth, far wider than the
// rounding in the two numbers. A speed that close to 1 but not on it drifts by
// a frame in a billion (over five hours at 48 kHz), so playing it directly
// repeats or skips one frame in that time; a tempo 0.01 BPM off is ten
// thousand times further.
[[nodiscard]] inline bool at_own_speed(double ticks_per_frame, double frames_per_tick) noexcept
    EVENFLOW_REALTIME
{
    return std::abs(ticks_per_frame * frames_per_tick - 1.0) <= 1.0e-9;
}

// Whether a stretched voice in High quality plays its source directly (AUD-32):
// at its own speed, and not transposed or detuned (AUD-43).
[[nodiscard]] inline bool plays_directly(const StretchPlan& plan, double ticks_per_frame,
                                         double frames_per_tick) noexcept EVENFLOW_REALTIME
{
    return plan.pitch_scale == 1.0 && at_own_speed(ticks_per_frame, frames_per_tick);
}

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
class AudioPlayer {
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
    // `ticks_per_frame` is the Transport's speed over the block: how far
    // stretched clips move on in the clip with each frame.
    void render(double* left, double* right, std::size_t frames, std::size_t fade_frames,
                double ticks_per_frame) noexcept EVENFLOW_REALTIME;

    // The clip playing (not fading out); audio is nullptr if none.
    [[nodiscard]] const Voice& playing() const noexcept { return playing_; }
    [[nodiscard]] const PendingAction& pending() const noexcept { return pending_; }
    // Nothing sounds, and nothing starts in the block begun: rendering adds
    // nothing (SIG-3).
    [[nodiscard]] bool idle() const noexcept
    {
        return playing_.audio == nullptr && due_in_ == not_due
               && std::all_of(fading_.begin(), fading_.end(),
                              [](const Voice& voice) { return voice.audio == nullptr; });
    }

private:
    static constexpr std::size_t not_due = static_cast<std::size_t>(-1);

    void start(ClipId clip, const AudioData* audio, const ClipSettings& settings,
               std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    void update_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    void fade_out_playing(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // Fades out the stretched clip playing while the same clip fades in from
    // where it is, played as `settings` now say (another Stretch mode, or in
    // High quality other Anchors or another loop).
    void crossfade_playing(const ClipSettings& settings, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    void render_voices(double* left, double* right, std::size_t frames, std::size_t fade_frames,
                       double ticks_per_frame) noexcept EVENFLOW_REALTIME;

    Voice playing_;
    std::array<Voice, 3> fading_{};
    PendingAction pending_;
    // Frames from here until the pending action takes effect, or not_due if
    // not in the block being rendered.
    std::size_t due_in_ = not_due;
};

} // namespace evenflow::engine
