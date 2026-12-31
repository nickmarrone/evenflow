// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The one place that decides when a launch or a stop of a Track's clips in the Grid takes
// effect (TR-12, GRID-5), and what follows by itself (NEXT-1). ClipPlayer does it.

#include "clip_player.hpp"
#include "timeline_follower.hpp"

#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace evenflow::engine {

// How long a clip plays until it has played through so many times: in ticks, or for an audio
// clip that is not stretched in frames.
struct PlayLength {
    Tick ticks = 0;
    std::int64_t frames = 0;
    friend bool operator==(const PlayLength&, const PlayLength&) noexcept = default;
};
[[nodiscard]] PlayLength play_length(const ClipNode& clip, int times) noexcept;

// What one Track plays of the Grid: at most one clip at a time (GRID-2), and the launch or
// stop that waits for its boundary (TR-12), of which there is at most one: a
// newer launch or stop replaces it (GRID-5). It takes effect on the exact sample
// of its boundary, inside a block; one asked for without quantization, on the
// first frame of the block. Beside it there is the Next Action of the clip playing, which
// happens when it is due and leaves what waits alone (NEXT-8).
//
// In each block: follow_transport(), the launches and stops asked for, then
// begin_block(), which settles all that starts and stops in the block. `clips` are always the
// track's, in the graph being rendered.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class TrackLaunches {
public:
    // Asked for at tick `asked`: plays `clip` from its start marker, in place of
    // the clip playing until then, from the next boundary of `quantization`, or at
    // once without any. `tempo` is the one there will be then, if that is known to be
    // another (GRID-45), so that it can be got ready. `velocity` is from 0 to 1 (GRID-81).
    // One asked for later in the block than on its first tick starts there. Without `asked`, it waits for the transport to play, as
    // if asked for then (TR-3). An inactive clip does nothing (AUD-46).
    void launch(const ClipNode& clip, std::optional<Tick> asked,
                const LaunchQuantization& quantization,
                std::optional<Tempo> tempo = std::nullopt, double velocity = 1.0) noexcept
        EVENFLOW_REALTIME;
    // The same, but from `place` in it rather than from its start marker (GRID-51): in ticks,
    // or for an audio clip that is not stretched in seconds of its file.
    void launch_from(const ClipNode& clip, std::optional<Tick> asked,
                     const LaunchQuantization& quantization, double place) noexcept
        EVENFLOW_REALTIME;
    // Moves the clip playing `steps` steps of `quantization` on, or back with a minus, or as
    // many 1/16 notes without any, at the start of the next block (GRID-50).
    void nudge(int steps, const LaunchQuantization& quantization, const ClipPlayer& sound) noexcept
        EVENFLOW_REALTIME;
    // The same for stopping the clip playing.
    void stop(std::optional<Tick> asked, const LaunchQuantization& quantization) noexcept
        EVENFLOW_REALTIME;

    // The same for going back to the Timeline (GRID-63). A Track that is with it does nothing,
    // but what waits is dropped.
    void go_back(std::optional<Tick> asked, const LaunchQuantization& quantization) noexcept
        EVENFLOW_REALTIME;
    // While the transport is stopped: the Track is with the Grid, or with the Timeline, at
    // once.
    void change_to(bool grid) noexcept EVENFLOW_REALTIME
    {
        leave_recording();
        *this = {};
        has_track_ = grid;
    }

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
    void press(const ClipNode& clip, std::optional<Tick> asked, const ClipPlayer& sound,
               double velocity = 1.0) noexcept EVENFLOW_REALTIME;
    void release(const ClipNode& clip, std::optional<Tick> asked, const ClipPlayer& sound) noexcept
        EVENFLOW_REALTIME;

    // First in each block: a clip that played stops if the transport did, and if the song
    // position moved under it, what waits does so for a boundary from there (SYNC-12).
    void follow_transport(const TransportBlock& block) noexcept EVENFLOW_REALTIME;
    // A part of that, and all there is to do before the rest of a block that a Scene's time
    // signature splits: what waits does so for a boundary of the new bars (TR-13).
    void follow_meter(const TransportBlock& block) noexcept EVENFLOW_REALTIME;

    // After an edit: a launch that waits, of a clip that is gone or no longer active, is
    // dropped.
    void follow(std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME;
    // A recording into a Slot (GRID-72) is a clip that is launched as any other: on its boundary
    // it begins in place of what plays, launched once more it ends on that one, and its clip
    // starts there (GRID-74). Any other launch or stop ends it too, and so does the transport
    // when it stops; no Next Action does (GRID-78).
    //
    // Ends it where it has come to: the track goes, or the device does.
    void leave_recording() noexcept EVENFLOW_REALTIME;
    // Whether `recording` still waits to begin.
    [[nodiscard]] bool waits_to_record(const SlotRecording& recording) const noexcept
        EVENFLOW_REALTIME
    {
        return waits_to_launch(recording.wanted().clip);
    }
    [[nodiscard]] bool records() const noexcept { return recording_ != nullptr; }

    // The clip playing is to stop on the first frame of the next block.
    void stop_now() noexcept EVENFLOW_REALTIME { now_ = {.kind = Action::Kind::stop}; }

    // Whether the Track is with the Grid (GRID-60). It starts with its Timeline, and what
    // starts or stops here takes it to the Grid at that moment, where it stays (GRID-61,
    // GRID-62, GRID-65): what the Timeline had from there on in the block is dropped.
    [[nodiscard]] bool has_track() const noexcept { return has_track_; }
    // The frame of the block begun at which that last changed in it, if it did.
    [[nodiscard]] std::optional<std::size_t> changed_at() const noexcept { return changed_at_; }
    // Forgets all but that.
    void reset() noexcept EVENFLOW_REALTIME
    {
        leave_recording();
        const bool had = has_track_;
        *this = {};
        has_track_ = had;
    }

    // Finds what starts and stops in `block`, and where, and tells `sound`, whose block has
    // begun. A stopped
    // transport stops the clip playing and drops what waits (TR-2), unless that waits for it
    // to play. When the Track goes back to its Timeline, `timeline` takes up `runs`; null if
    // it has none. `frame` is the device's on which the block begins.
    void begin_block(const TransportBlock& block, std::span<const ClipNode> clips,
                     ClipPlayer& sound, TimelineFollower& timeline, const TimelineRuns* runs,
                     std::uint64_t frame) noexcept EVENFLOW_REALTIME;

    // The clip waiting to launch, or else the one that a Next Action launches within a bar
    // (NEXT-7).
    [[nodiscard]] std::optional<ClipId> pending() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool stop_waits() const noexcept { return waiting_.kind == Action::Kind::stop; }

    // How long after the block begun the Next Action of the clip playing is due, if it has
    // one (UI-35).
    [[nodiscard]] std::optional<Tick> next_left() const noexcept { return next_left_; }
    // The same for the clip that is pending(), and for a stop that waits (UI-70).
    [[nodiscard]] std::optional<Tick> pending_left() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::optional<Tick> stop_left() const noexcept
    {
        return stop_waits() ? waits_left_ : std::nullopt;
    }
    // The tick at which the Track goes back to its Timeline, if that waits for one that is
    // known, and how long that is after the block begun.
    [[nodiscard]] std::optional<Tick> goes_back_at() const noexcept
    {
        return waiting_.kind == Action::Kind::go_back && !waiting_.held
                   ? std::optional(waiting_.tick)
                   : std::nullopt;
    }
    [[nodiscard]] std::optional<Tick> back_left() const noexcept
    {
        return waiting_.kind == Action::Kind::go_back ? waits_left_ : std::nullopt;
    }

private:
    friend PlayLength play_length(const ClipNode& clip, int times) noexcept;
    struct Action {
        enum class Kind : std::uint8_t { none, launch, stop, go_back };
        Kind kind = Kind::none;
        ClipId clip{}; // for a launch
        // For one that waits: the boundaries it may take,
        LaunchQuantization quantization = LaunchQuantization::none();
        Tick tick = 0; // the one it does,
        std::optional<Tempo> tempo{}; // for a launch: see launch()
        std::optional<double> place{}; // and launch_from()
        double velocity = 1.0;
        bool held = false; // which is not known until the transport plays
        bool transports = false; // a stop, of the transport itself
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
        [[nodiscard]] Into in(std::size_t ahead, const Pace& pace) const noexcept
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
    void look_at_clip(const TransportBlock& block, std::span<const ClipNode> clips,
                      ClipPlayer& sound) noexcept EVENFLOW_REALTIME;
    void nudge_clip(const ClipNode& clip, const TransportBlock& block, ClipPlayer& sound) noexcept
        EVENFLOW_REALTIME;
    // `clip` is at `place` at tick `at`: where its end is from there.
    void find_end(Tick at, double place) noexcept EVENFLOW_REALTIME;
    // When `tick` is in the block: before it, on its first frame.
    [[nodiscard]] static Due due_at(const TransportBlock& block, Tick tick) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] std::optional<Due> next_due(const TransportBlock& block) const noexcept
        EVENFLOW_REALTIME;
    // Adds a change to the block's, as it leaves the track.
    void start_clip(const ClipNode& clip, std::optional<double> place, const Due& at,
                    std::span<const ClipNode> clips, ClipPlayer& sound,
                    double velocity = 1.0) noexcept EVENFLOW_REALTIME;
    void stop_clip(const Due& at, ClipPlayer& sound, bool goes_back = false) noexcept EVENFLOW_REALTIME;
    // The Timeline of the Track in a block, for when it goes back.
    struct Timeline {
        const TransportBlock& block;
        TimelineFollower& follower;
        const TimelineRuns* runs = nullptr;
    };
    void carry_out(const Action& action, const Due& at, std::span<const ClipNode> clips,
                   ClipPlayer& sound, const Timeline& timeline) noexcept EVENFLOW_REALTIME;
    void do_next(const Due& at, std::span<const ClipNode> clips, ClipPlayer& sound) noexcept
        EVENFLOW_REALTIME;
    void draw(const ClipNode& clip, std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME;
    // `clip` is recorded into its Slot: true if that begins or ends at `at`, and with it all
    // that happens there.
    [[nodiscard]] bool record_clip(const ClipNode& clip, const Due& at, ClipPlayer& sound) noexcept
        EVENFLOW_REALTIME;
    void end_recording(const Due& at) noexcept EVENFLOW_REALTIME;
    // What to get ready for after the block, and what the UI shows of it.
    void look_ahead(const TransportBlock& block, std::span<const ClipNode> clips,
                    ClipPlayer& sound) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool waits_to_launch(ClipId clip) const noexcept EVENFLOW_REALTIME;
    void ask(Action action, std::optional<Tick> asked,
             const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME;
    // Ticks between its boundaries; 0 for at once.
    [[nodiscard]] Tick step(const LaunchQuantization& quantization) const noexcept EVENFLOW_REALTIME
    {
        return quantization.step(meter_.signature.ticks_per_bar());
    }
    void take_track(const Due& at, ClipPlayer& sound) noexcept EVENFLOW_REALTIME;

    bool has_track_ = false;
    Tick begins_ = 0; // the block's first tick
    std::optional<std::size_t> changed_at_{};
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
    // What is recorded into a Slot now, which the track's clips hold, and from which tick on.
    SlotRecording* recording_ = nullptr;
    Tick recorded_from_ = 0;
    std::uint64_t frame_ = 0; // the device's, on which the block begun does

    std::optional<ClipId> next_clip_{}; // pending by a Next Action
    std::optional<Tick> next_left_{};
    std::optional<Tick> waits_left_{}; // of waiting_
};

} // namespace evenflow::engine
