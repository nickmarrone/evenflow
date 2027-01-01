// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What an Audio Track plays: its clips as compiled, the voices that sound them
// (AUD-10, AUD-40..48), and the fades between one and the next (RT-2).

#include "pace.hpp"
#include "stretch_engine.hpp"

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/stretch.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace evenflow::engine {

struct SlicePlan; // slice_voice.hpp

// How a stretched clip plays (AUD-10, AUD-30): where each moment of the clip
// falls in the audio, and the part of the clip that plays, in ticks.
// Immutable once compiled; the graph's ClipNode owns it, and the voices
// playing it point to it.
struct StretchPlan {
    // Smooth: the track's stretchers, which its voices play through.
    // Null for Tape.
    std::shared_ptr<StretcherPool> stretchers;
    AnchorMap map;
    double start_tick = 0.0;
    double end_tick = 0.0; // without a loop, where the clip stops
    bool loop = false;
    double loop_start_tick = 0.0;
    double loop_end_tick = 0.0; // after loop_start_tick
    // Smooth: the factor the pitch is moved by (AUD-43), exactly 1
    // where there is no transposition. The stretchers are made for it.
    double pitch_scale = 1.0;
    // Smooth: where a voice plays its source directly, its stretcher is not fed, and is got
    // ready only once the tempo moves away (FRZ-5). Of what was rendered of a frozen track.
    bool rests = false;
    // In Slices, where it is cut.
    std::shared_ptr<const SlicePlan> slices{};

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

// The fades of a clip on the Timeline (TED-11), by how far it is in: in ticks for a stretched
// one, else in frames of the audio it plays.
struct EdgeFades {
    double in = 0.0; // how long, or 0
    double out = 0.0;
    double total = 0.0; // how long the clip is
    double in_curve = 0.0;
    double out_curve = 0.0;

    [[nodiscard]] double gain_at(double since) const noexcept EVENFLOW_REALTIME;
    friend bool operator==(const EdgeFades&, const EdgeFades&) noexcept = default;
};

// How a clip takes over from the one before it (TED-13).
struct TakeOver {
    std::size_t frames = 0; // over how many, or 0 for no crossfade
    std::size_t done = 0;   // so many of which are over
    bool equal_power = false;
};

// How a clip plays (AUD-40..46), in frames of the audio it plays.
struct ClipSettings {
    std::size_t start = 0; // the first frame that plays
    std::size_t end = 0;   // the frame after the last one that plays
    double gain = 1.0;     // linear
    // At either edge, unless a fade is there.
    bool declick_in = true;
    bool declick_out = true;
    EdgeFades fades{};
    // Not null: the clip is stretched and plays by this plan; `start`, `end`
    // and the declicks then do not apply.
    const StretchPlan* stretch = nullptr;
    friend bool operator==(const ClipSettings&, const ClipSettings&) noexcept = default;
};

// An audio clip as compiled: what it plays, and how.
struct AudioClipNode {
    // Keeps the samples alive for as long as any graph holding them does.
    std::shared_ptr<const AudioData> audio;
    const AudioData* turned = nullptr; // SelectedAudio::turned
    // The same sound in memory, which plays from when it was recorded until this has been read.
    const AudioData* from_memory = nullptr;
    ClipSettings settings;
    // What settings.stretch points to, if the clip is stretched.
    std::shared_ptr<const StretchPlan> plan;
};

// One clip sounding on a track.
struct Voice {
    const AudioData* audio = nullptr; // nullptr: silent
    ClipId clip{};
    std::size_t position = 0;    // the next frame of `audio` to play
    std::size_t fade_length = 0; // 0: not fading out
    std::size_t fade_left = 0;   // while fading: frames until silent
    // While it takes over from another clip: over how many frames, and how many are left. It
    // and the clip that fades out are at equal power, or else their gains add up to 1.
    std::size_t come_length = 0;
    std::size_t come_left = 0;
    bool comes_at_equal_power = false;
    bool goes_at_equal_power = false;
    // The clip's own fades, and how far in it is by their measure.
    EdgeFades fades{};
    double since = 0.0;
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
    // A stretched voice in Smooth (high_quality_voice.hpp): its
    // stretcher, and where it is feeding it from. `tick` then does not wrap
    // round the loop; the feeding position counts the loop passes in
    // feed_offset.
    Stretcher* stretcher = nullptr;
    std::int64_t feed_frame = 0; // the next frame of `audio` to feed
    double feed_tick = 0.0;      // its tick in the clip, plus feed_offset
    double feed_offset = 0.0;
    double ratio = 0.0;          // output frames per input frame; 0 until primed
    bool takes_up = false;       // it is making up what it is off its tick
    std::size_t trim = 0;        // output frames still to drop (the start delay)
    bool lead_with_audio = false;
    bool sounded = false; // it has been rendered: `direct` below is set
    // Where the plan lets its stretcher rest (StretchPlan::rests).
    enum class Rest : std::uint8_t {
        none,  // it is fed
        rests, // it is not
        wakes, // it is got ready to take over from direct play in `wakes_in` frames
    };
    Rest rest = Rest::none;
    std::size_t wakes_in = 0;
    std::size_t direct_for = 0; // so many frames that could have done without it
    bool leaves_direct = false; // it has woken, and is heard alone once before direct play is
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

    // In Slices: the one that sounds, and for how many frames it has. A slice goes on at its
    // own speed however the tempo moves, so this counts them.
    std::size_t slice = 0;
    double since_slice = 0.0;
    bool in_slice = false; // the two are known
    double groove = 1.0; // the Project's amount of it as that slice began (GRV-4)

    // One that is played from the disk (DSK-5): whether what it needs is not there, how far it
    // has faded out for that, of `lack_length` frames, and whether it reads nothing at all.
    bool lacks = false;
    bool reads_nothing = false;
    std::size_t lacking = 0;
    std::size_t lack_length = 1;
    bool waits = false; // AudioPlayer::set_waits_for_disk()
    // The same for what a stretcher is fed.
    bool feeds_nothing = false;
    // It is to fade out, but goes on until what takes over has its sound (DSK-3).
    bool stays = false;

    // The declick fades' own gain at `frame`.
    [[nodiscard]] double edge_gain(std::size_t frame) const noexcept EVENFLOW_REALTIME;
    // The gain of the next frame but for the declicks', with all that moves it one frame on;
    // the voice moves `by` through its fades with it.
    [[nodiscard]] double next_gain(double by) noexcept EVENFLOW_REALTIME
    {
        if (gain_stands_for(by)) {
            since += by;
            return gain;
        }
        return next_moving_gain(by);
    }
    // Whether next_gain() stays as it is while the voice moves so far through its fades.
    [[nodiscard]] bool gain_stands_for(double moves) const noexcept EVENFLOW_REALTIME
    {
        return gain_left == 0 && fade_length == 0 && come_left == 0 && !lacks && lacking == 0
               && (fades.in <= 0.0 || since >= fades.in)
               && (fades.out <= 0.0 || since + moves <= fades.total - fades.out);
    }
    [[nodiscard]] double next_moving_gain(double by) noexcept EVENFLOW_REALTIME;
    // Goes on with these fades from there, without a step.
    void take_fades(const EdgeFades& now, double at, std::size_t frames) noexcept
        EVENFLOW_REALTIME;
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

// How long after its start marker a clip starts (Legato, GRID-36; a place in it, GRID-50 and
// 51): a stretched one in ticks, another in frames.
struct Into {
    double ticks = 0.0;
    std::size_t frames = 0;
    // As if it had played from its start (TR-16): its notes that began before and are not
    // over sound too.
    bool resumes = false;

    [[nodiscard]] bool part_way() const noexcept { return frames != 0 || ticks != 0.0; }
};

// Frames [first, end) of a clip's audio.
struct FrameSpan {
    std::size_t first = 0;
    std::size_t end = 0;
};
// Of a loop, what is up to its end and what is from its start.
// Slices have one more: the next slice may begin far from where this one is.
using FrameSpans = std::array<FrameSpan, 3>;

// What of the audio is read by `voice` in its next `frames` frames.
[[nodiscard]] FrameSpans read_next(const Voice& voice, std::size_t frames,
                                   const Pace& pace) noexcept EVENFLOW_REALTIME;
// What is read of `clip` in its first `frames` frames when it starts so far in.
[[nodiscard]] FrameSpans read_first(const AudioClipNode& clip, const Into& into,
                                    std::size_t frames, const Pace& pace) noexcept
    EVENFLOW_REALTIME;

// What is held of a sound that is played from the disk, for as long as this lives. Any sound
// that is in memory is.
class HeldSpans {
public:
    HeldSpans(const DiskSound* sound, const FrameSpans& spans) noexcept EVENFLOW_REALTIME;
    // If it `waits`, until they are there or cannot be read.
    HeldSpans(const DiskSound* sound, const FrameSpans& spans, bool waits) noexcept
        EVENFLOW_REALTIME;
    ~HeldSpans() noexcept EVENFLOW_REALTIME;
    HeldSpans(const HeldSpans&) = delete;
    HeldSpans& operator=(const HeldSpans&) = delete;
    HeldSpans(HeldSpans&&) = delete;
    HeldSpans& operator=(HeldSpans&&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return holds_; }

private:
    [[nodiscard]] bool hold() const noexcept EVENFLOW_REALTIME;

    const DiskSound* sound_;
    FrameSpans spans_;
    bool holds_ = true;
};

// One sample of `data` (`size` frames long) at fractional frame `position`,
// by cubic interpolation through the four frames around it (Catmull-Rom):
// exact on a straight line, and on a whole frame it returns that frame. Frames
// beyond the data's ends count as the end frame, so the interpolation never
// rings past them; positions outside the data are silent.
[[nodiscard]] double interpolate(const float* data, std::ptrdiff_t size, double position) noexcept
    EVENFLOW_REALTIME;

// Where direct play reads the source of a clip that goes round, for `read` by
// Voice::follow_speed(): that is up to half a frame beside the voice's place, which at either
// end of a file of `size` frames can be outside it. There the loop's other end goes on.
[[nodiscard]] double read_round(const StretchPlan& plan, std::ptrdiff_t size, double read) noexcept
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

// Asks the disk, if `clip` is played from there, for the first `frames` frames that it plays
// from `into` on.
void want_first(const AudioClipNode& clip, const Into& into, std::size_t frames,
                const Pace& pace) noexcept EVENFLOW_REALTIME;

// Whether a stretched voice in Smooth plays its source directly (AUD-32):
// at its own speed, and not transposed or detuned (AUD-43).
[[nodiscard]] inline bool plays_directly(const StretchPlan& plan, double ticks_per_frame,
                                         double frames_per_tick) noexcept EVENFLOW_REALTIME
{
    return plan.pitch_scale == 1.0 && at_own_speed(ticks_per_frame, frames_per_tick);
}

// The sound of an Audio Track's clips: at most one plays at a time (GRID-2),
// and clips that were stopped, replaced or removed fade out (RT-2). Every fade
// lasts exactly the fade length it was started with, so a voice that began
// fading is silent that many frames later. When a clip starts or stops is the
// ClipPlayer's to say.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class AudioPlayer {
public:
    // How loud the clip is that start() plays next, or the one playing from the next follow()
    // on: 1 as it is.
    void set_level(double level) noexcept EVENFLOW_REALTIME { level_ = level; }
    // Plays `clip` from its start marker, or from `into` after it, where it fades in; if
    // it would be over by then, nothing plays. The clip playing until now fades out.
    void start(ClipId id, const AudioClipNode& clip, std::size_t fade_frames,
               Into into = {}, const TakeOver& over = {}) noexcept EVENFLOW_REALTIME;
    // The stretched clip playing is so many ticks after its start, by which its fades go.
    void set_since(double ticks, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // How many clips can be got ready side by side, each in a place of its own.
    static constexpr std::size_t most_prepared = 3;
    // In `place`, gets `clip` ready to start() in `lead` frames, after the `frames` frames now
    // rendered: in Smooth, what its stretcher must be fed before it gives
    // the clip's first sample, a little in each call. The stretcher is the
    // clip's until it starts, another is got ready there, or drop_prepared(); so also when a
    // clip that was not got ready starts, which may need the stretcher. `into` is where it
    // will start if the tempo stays; if it then starts elsewhere, this was in vain.
    void prepare(std::size_t place, ClipId id, const AudioClipNode& clip, std::size_t frames,
                 std::size_t lead, const Pace& pace, Into into = {}) noexcept
        EVENFLOW_REALTIME;
    void drop_prepared(std::size_t place) noexcept EVENFLOW_REALTIME;
    void drop_prepared() noexcept EVENFLOW_REALTIME;
    // Whether nothing is left to do for the clip there until it starts.
    [[nodiscard]] bool is_ready(std::size_t place) const noexcept EVENFLOW_REALTIME
    {
        const Prepared& prepared = prepared_[place];
        return prepared.clip != ClipId{} && prepared.steps == 0 && has_sound(place);
    }
    // Whether the sound it begins with is there, if a clip there is played from the disk (DSK-3).
    [[nodiscard]] bool has_sound(std::size_t place) const noexcept EVENFLOW_REALTIME;
    // The clip got ready there; ClipId{} if none is.
    [[nodiscard]] ClipId prepared(std::size_t place) const noexcept
    {
        return prepared_[place].clip;
    }
    // After an edit: the clip got ready there is now `clip`.
    void follow_prepared(std::size_t place, const AudioClipNode& clip) noexcept
        EVENFLOW_REALTIME;
    // Fades out the clip playing, if any, which it gives.
    Voice& stop(std::size_t fade_frames, const TakeOver& over = {}) noexcept EVENFLOW_REALTIME;
    // After an edit: the clip playing is now `clip`. It takes up the new
    // settings: its gain moves over fade_frames, its end moves (fading out if
    // it now lies behind the position), without a step in the sound (AUD-48).
    // With other audio than it plays, it fades out.
    void follow(const AudioClipNode& clip, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

    // Adds the next `frames` frames of every voice to `left` and `right`.
    // `pace` is the Transport's speed over the block: how far
    // stretched clips move on in the clip with each frame.
    void render(double* left, double* right, std::size_t frames, std::size_t fade_frames,
                const Pace& pace) noexcept EVENFLOW_REALTIME;

    // After a block: has each clip in Smooth leave the step of its stretcher that the next
    // block of `frames` frames needs, if it needs one (high_quality_voice.hpp).
    void feed_ahead(std::size_t frames, const Pace& pace) noexcept EVENFLOW_REALTIME;
    // Puts the stretchers with a step left to do, as many as there is room for,
    // into `into`. Returns how many. Any thread may then do them
    // (Stretcher::do_step()) until the next block.
    std::size_t steps_left(std::span<Stretcher*> into) const noexcept EVENFLOW_REALTIME;

    // The clip playing (not fading out); audio is nullptr if none.
    // Where in it the clip playing is: a stretched one in ticks, another in frames of the
    // audio.
    [[nodiscard]] double place() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] const Voice& playing() const noexcept { return playing_; }
    // How far through the part that plays the clip playing, `clip`, is, 0 to 1:
    // in ticks if it is stretched, else in frames.
    [[nodiscard]] double progress(const AudioClipNode& clip) const noexcept EVENFLOW_REALTIME;
    // Nothing sounds: rendering adds nothing (SIG-3), though a clip may be got
    // ready.
    [[nodiscard]] bool idle() const noexcept
    {
        return playing_.audio == nullptr
               && std::all_of(fading_.begin(), fading_.end(),
                              [](const Voice& voice) { return voice.audio == nullptr; });
    }

    // Whether sound that is not there yet is waited for, instead of being silent (DSK-8).
    void set_waits_for_disk(bool waits) noexcept EVENFLOW_REALTIME { waits_for_disk_ = waits; }
    // How often a clip that sounds has begun to lack what it needs from the disk (DSK-5).
    [[nodiscard]] std::uint32_t times_lacking() const noexcept { return times_lacking_; }

private:
    // The clip playing goes over to another place in it, or to another clip part way in, whose
    // sound may have to come from the disk: what sounded goes on till then (DSK-3).
    [[nodiscard]] bool goes_over() const noexcept EVENFLOW_REALTIME
    {
        return std::ranges::any_of(fading_, &Voice::stays);
    }
    void wait_to_go_over(std::size_t frames, std::size_t fade_frames, const Pace& pace) noexcept
        EVENFLOW_REALTIME;

    void render_voice(Voice& voice, double* left, double* right, std::size_t frames,
                      std::size_t fade_frames, const Pace& pace) noexcept EVENFLOW_REALTIME;
    // Fades out the stretched clip playing while the same clip fades in from
    // where it is, played as `settings` now say (another Stretch mode, or in
    // Smooth other Anchors or another loop).
    void crossfade_playing(const AudioClipNode& clip, double tick,
                           std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // The clip is reversed now, or no longer (TED-10): goes on as far in as it is.
    void turn_round(const AudioClipNode& clip, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

    // A clip to start, silent till then; what is left to do for it, about,
    // and the frames until the next bit of that.
    struct Prepared {
        ClipId clip{};
        Voice voice{}; // in Smooth only
        const DiskSound* sound = nullptr; // that it is played from, and what it begins with
        FrameSpans begins{};
        double into = 0.0; // Into::ticks
        std::size_t steps = 0;
        std::size_t wait = 0;
    };

    Voice playing_;
    std::array<Voice, 3> fading_{};
    std::array<Prepared, most_prepared> prepared_{};
    double level_ = 1.0; // set_level()
    std::uint32_t times_lacking_ = 0;
    std::size_t goes_over_within_ = 0; // frames, while goes_over()
    bool waits_for_disk_ = false;
};

} // namespace evenflow::engine
