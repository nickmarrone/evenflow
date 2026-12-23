// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a Track plays, Audio or MIDI: its clips as compiled, and the one place
// that decides when a launch or a stop takes effect (TR-12, GRID-5). The sound
// and the notes are the AudioPlayer's and the MidiPlayer's.

#include "audio_player.hpp"
#include "midi_player.hpp"
#include "next_action_node.hpp"
#include "track_notes.hpp"

#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>

namespace evenflow::engine {

// A clip a Track can play. Immutable once compiled.
struct ClipNode {
    ClipId id{};
    // An inactive clip does not play when launched (AUD-46).
    bool active = true;
    // The clip's own, or else the Project's (TR-11).
    LaunchQuantization launch_quantization = LaunchQuantization::none();
    LaunchMode launch_mode = LaunchMode::trigger;
    // Starts as far in as the clip it replaces is (GRID-36).
    bool legato = false;
    std::variant<AudioClipNode, MidiClipNode> content;
    // Set once all of the track's clips are there (compile_next_actions()).
    NextActionNode next{};
};

// How long a clip plays until it has played through so many times: in ticks, or for an audio
// clip that is not stretched in frames.
struct PlayLength {
    Tick ticks = 0;
    std::int64_t frames = 0;
    friend bool operator==(const PlayLength&, const PlayLength&) noexcept = default;
};
[[nodiscard]] PlayLength play_length(const ClipNode& clip, int times) noexcept;

// What one Track plays: at most one clip at a time (GRID-2), and the launch or
// stop that waits for its boundary (TR-12), of which there is at most one: a
// newer launch or stop replaces it (GRID-5). It takes effect on the exact sample
// of its boundary, inside a block; one asked for without quantization, on the
// first frame of the block. Beside it there is the Next Action of the clip playing, which
// happens when it is due and leaves what waits alone (NEXT-8).
//
// In each block: follow_transport(), the launches and stops asked for, then
// begin_block(), which settles all that starts and stops in the block, then render_midi() for
// a MIDI Track, then render_audio(), in one call or several.
// `clips` are always the track's, in the graph being rendered: the player knows a
// clip by its id, so a newer graph (RT-2) carries it over as it is.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class TrackPlayer {
public:
    // Asked for at tick `asked`: plays `clip` from its start marker, in place of
    // the clip playing until then, from the next boundary of `quantization`, or at
    // once without any. `tempo` is the one there will be then, if that is known to be
    // another (GRID-45), so that it can be got ready. Without `asked`, it waits for the transport to play, as
    // if asked for then (TR-3). An inactive clip does nothing (AUD-46).
    void launch(const ClipNode& clip, std::optional<Tick> asked,
                const LaunchQuantization& quantization,
                std::optional<Tempo> tempo = std::nullopt) noexcept EVENFLOW_REALTIME;
    // The same, but from `place` in it rather than from its start marker (GRID-51): in ticks,
    // or for an audio clip that is not stretched in seconds of its file.
    void launch_from(const ClipNode& clip, std::optional<Tick> asked,
                     const LaunchQuantization& quantization, double place) noexcept
        EVENFLOW_REALTIME;
    // Moves the clip playing `steps` steps of `quantization` on, or back with a minus, or as
    // many 1/16 notes without any, at the start of the next block (GRID-50).
    void nudge(int steps, const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME;
    // The same for stopping the clip playing.
    void stop(std::optional<Tick> asked, const LaunchQuantization& quantization) noexcept
        EVENFLOW_REALTIME;

    // What the Scene playing leads to by itself at `tick`: `clip` starts, or without one the
    // track stops (NEXT-10). For the next block begun only. At the same moment, it goes before
    // the Next Action of the clip playing (NEXT-12) and after the user's.
    void come(const ClipNode* clip, Tick tick, std::optional<Tempo> tempo) noexcept
        EVENFLOW_REALTIME;

    // Drops the launch or stop that waits, so that what plays plays on (GRID-41).
    void cancel() noexcept EVENFLOW_REALTIME;

    // The clip's own launch control goes down or up, at tick `asked` (GRID-30 to 34):
    // what that does is up to the clip's launch mode, on the boundaries of its own
    // launch quantization. A launch or stop from elsewhere takes over from a control
    // that is held, which then does nothing when it goes up.
    void press(const ClipNode& clip, std::optional<Tick> asked) noexcept EVENFLOW_REALTIME;
    void release(const ClipNode& clip, std::optional<Tick> asked) noexcept EVENFLOW_REALTIME;

    // First in each block: a clip that played stops if the transport did, and goes
    // on if the song position moved under it, when what waits does so for a
    // boundary from there (SYNC-12).
    void follow_transport(const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // A part of that, and all there is to do before the rest of a block that a Scene's time
    // signature splits: what waits does so for a boundary of the new bars (TR-13).
    void follow_meter(const TransportBlock& block) noexcept EVENFLOW_REALTIME;

    // After an edit: goes on with `clips`. The clip playing takes up its new
    // settings, or stops if it is gone or no longer active; a launch of such a
    // clip that waits is dropped.
    void follow(std::span<const ClipNode> clips, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    // The Track is gone: fades out its sound. Its notes are ended elsewhere.
    void fade_out(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

    // Finds what starts and stops in `block`, and where. A stopped transport stops the
    // clip playing and drops what waits (TR-2), unless that waits for it to play.
    void begin_block(const TransportBlock& block, std::span<const ClipNode> clips) noexcept
        EVENFLOW_REALTIME;
    // A MIDI Track's notes of the whole block.
    void render_midi(const TransportBlock& block, std::span<const ClipNode> clips,
                     BlockNotes& out) noexcept EVENFLOW_REALTIME;
    // Adds the next `frames` frames of an Audio Track's clips to `left` and
    // `right` (see AudioPlayer::render()).
    void render_audio(std::span<const ClipNode> clips, double* left, double* right,
                      std::size_t frames, std::size_t fade_frames,
                      double ticks_per_frame) noexcept EVENFLOW_REALTIME;
    // What that left to do before the next call (see AudioPlayer::steps_left()).
    std::size_t steps_left(std::span<Stretcher*> into) const noexcept EVENFLOW_REALTIME
    {
        return audio_.steps_left(into);
    }

    // Nothing sounds, and nothing starts in the block begun or so soon after it
    // that it must be got ready: render_audio() would do nothing (SIG-3).
    [[nodiscard]] bool idle() const noexcept
    {
        return next_change_ == change_count_ && lead_ == not_due && audio_.idle();
    }
    // The clip playing (not one fading out), and the clip waiting to launch, or else the one
    // that a Next Action launches within a bar (NEXT-7).
    [[nodiscard]] std::optional<ClipId> playing() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::optional<ClipId> pending() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool stop_waits() const noexcept { return waiting_.kind == Action::Kind::stop; }
    // How far the clip playing is through the part that plays (AUD-40, MID-10),
    // from its start marker to its end, or with a loop to the loop's end: 0 to
    // 1, and 0 while none plays.
    [[nodiscard]] double progress(std::span<const ClipNode> clips) const noexcept
        EVENFLOW_REALTIME;

    // How long after the block begun the Next Action of the clip playing is due, if it has
    // one (UI-35).
    [[nodiscard]] std::optional<Tick> next_left() const noexcept { return next_left_; }
    // The same for the clip that is pending(), and for a stop that waits (UI-70).
    [[nodiscard]] std::optional<Tick> pending_left() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::optional<Tick> stop_left() const noexcept EVENFLOW_REALTIME;

    // A clip starting or stopping in the block begun, also for what it triggers (MOD-21):
    // on which frame of the block.
    struct Change {
        std::uint32_t frame = 0;
        bool starts = false; // else it stops
        Tick tick = 0;       // which that frame plays
        ClipId clip{};       // the one that starts,
        Into into{};         // and how far in
    };
    // Those of the block begun, in their order.
    [[nodiscard]] std::span<const Change> changes() const noexcept EVENFLOW_REALTIME
    {
        return {changes_.data(), change_count_};
    }

private:
    friend PlayLength play_length(const ClipNode& clip, int times) noexcept;
    struct Action {
        enum class Kind : std::uint8_t { none, launch, stop };
        Kind kind = Kind::none;
        ClipId clip{}; // for a launch
        // For one that waits: the boundaries it may take,
        LaunchQuantization quantization = LaunchQuantization::none();
        Tick tick = 0; // the one it does,
        std::optional<Tempo> tempo{}; // for a launch: see launch()
        std::optional<double> place{}; // and launch_from()
        bool held = false; // which is not known until the transport plays
    };
    // Where a clip that plays by ticks plays.
    struct Part {
        double start = 0.0;
        double end = 0.0; // of the loop if it loops
        bool loop = false;
        double loop_begin = 0.0;
        friend bool operator==(const Part&, const Part&) noexcept = default;
    };
    // The clip playing, and with a Next Action that is due after it has ended, the one that
    // played last.
    struct Playing {
        std::optional<ClipId> clip{};
        Part part{};            // unless
        bool by_frames = false; // it is an audio clip that is not stretched
        Tick started = 0;      // or when the time began again (Play on)
        int passes = 0;        // since then
        Tick pass_end = 0;     // the next time it comes to the end of `part`
        std::int64_t frames_left = 0; // the same for one by frames, from the block's first
        NextActionNode next{};
        NextActionNode::Choice drawn{}; // what that comes to
        bool done = false; // the clip has ended, and what was linked to that has happened
    };
    // When, and on which frame of the block, if it is in it.
    struct Due {
        Tick tick = 0;
        std::size_t frame = not_due;
    };
    static constexpr std::size_t not_due = static_cast<std::size_t>(-1);
    // Kept in one block at most; what is beyond them is late. The shortest step there is, a 1/32 triplet at 999 BPM, is 5 ms: more than a
    // block of 8192 frames at 48 kHz holds.
    static constexpr std::size_t max_changes = 48;

    // A launch control that is down, for a mode that asks what happens when it goes up.
    struct Held {
        ClipId clip{};
        LaunchMode mode = LaunchMode::trigger; // no control is held
        bool started = false;                  // the clip has, since it went down
    };

    // How long ago the clip playing started, or with Legato the one that began the row of
    // clips that took over from each other (GRID-36). Audio counts what it renders: `rate`
    // ticks for each of `elapsed` frames after `ticks`, one product rather than a long
    // sum, so that it stays exact. Notes go by the transport's tick.
    struct Since {
        double ticks = 0.0;
        double rate = 0.0;
        std::size_t elapsed = 0;
        std::size_t frames = 0; // in all
        Tick tick = 0;          // when that was

        void advance(std::size_t by, double ticks_per_frame) noexcept EVENFLOW_REALTIME;
        // In `ahead` more frames.
        [[nodiscard]] Into in(std::size_t ahead, double ticks_per_frame) const noexcept
            EVENFLOW_REALTIME;
    };
    // Whether `clip`, started then, takes over the time of the one playing.
    [[nodiscard]] bool takes_over(const ClipNode& clip, const Due& at) const noexcept
        EVENFLOW_REALTIME;

    // How far in `place` of the clip is, as launch_from() has it.
    [[nodiscard]] Into into_place(const ClipNode& clip, double place) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] static Part part_of(const ClipNode& clip) noexcept EVENFLOW_REALTIME;
    // begin_block()'s steps. What an edit or a nudge did to the clip playing.
    void look_at_clip(const TransportBlock& block, std::span<const ClipNode> clips) noexcept
        EVENFLOW_REALTIME;
    void nudge_clip(const ClipNode& clip, const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // `clip` is at `place` at tick `at`: where its end is from there.
    void find_end(Tick at, double place) noexcept EVENFLOW_REALTIME;
    // When `tick` is in the block: before it, on its first frame.
    [[nodiscard]] static Due due_at(const TransportBlock& block, Tick tick) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] std::optional<Due> next_due(const TransportBlock& block) const noexcept
        EVENFLOW_REALTIME;
    // Adds a change to the block's, as it leaves the track.
    void start_clip(const ClipNode& clip, std::optional<double> place, const Due& at,
                    std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME;
    void stop_clip(const Due& at) noexcept EVENFLOW_REALTIME;
    void carry_out(const Action& action, const Due& at, std::span<const ClipNode> clips) noexcept
        EVENFLOW_REALTIME;
    void do_next(const Due& at, std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME;
    void draw(const ClipNode& clip, std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME;
    // What to get ready for after the block, and what the UI shows of it.
    void look_ahead(const TransportBlock& block, std::span<const ClipNode> clips) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] bool waits_to_launch(ClipId clip) const noexcept EVENFLOW_REALTIME;
    void ask(Action action, std::optional<Tick> asked,
             const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME;
    // Ticks between its boundaries; 0 for at once.
    [[nodiscard]] Tick step(const LaunchQuantization& quantization) const noexcept EVENFLOW_REALTIME
    {
        return quantization.step(meter_.signature.ticks_per_bar());
    }
    AudioPlayer audio_; // idle on a MIDI Track
    MidiPlayer midi_;   // idle on an Audio Track
    // What happens on the first frame of the next block rendered. A launch that
    // waits may be asked for after it, so it is apart from that.
    Action now_;
    Action waiting_;
    Action coming_; // see come()
    Held held_;
    Playing playing_;
    Since since_;
    Meter meter_; // of the last block
    double sample_rate_ = 0.0;
    Tick nudge_ = 0;            // yet to be made
    std::uint64_t draws_ = 0;   // since the transport started (NEXT-14)

    // What begin_block() settled, for the render calls to do. A nudge comes before all else.
    std::optional<Into> nudged_{};
    std::size_t rendered_ = 0; // frames of the block
    // Frames from the end of the block until the next launch, or not_due if that is further
    // off than it takes to get ready.
    std::size_t lead_ = not_due;
    double lead_rate_ = 0.0; // ticks per frame there, or 0 for the same as now
    ClipId ahead_{};         // the clip launched then,
    Into ahead_into_{};      // and how far in
    std::optional<ClipId> next_clip_{}; // pending by a Next Action
    std::optional<Tick> next_left_{};
    std::optional<Tick> waits_left_{}; // of waiting_
    std::array<Change, max_changes> changes_{};
    std::size_t change_count_ = 0;
    std::size_t next_change_ = 0; // the first of them yet to be made
};

} // namespace evenflow::engine
