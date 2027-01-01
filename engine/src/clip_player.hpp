// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Plays what was decided for a Track, Audio or MIDI: which clip starts or stops on which
// frame of a block, and what to get ready for after it. Who decides that (TrackLaunches for
// the Grid) knows nothing of voices and notes, and this nothing of launches.

#include "audio_player.hpp"
#include "clip_places.hpp"
#include "midi_player.hpp"
#include "next_action_node.hpp"
#include "pace.hpp"
#include "track_notes.hpp"

#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/slot_recording.hpp>
#include <evenflow/engine/transport.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <variant>

namespace evenflow::engine {

// A clip a Track can play. Immutable once compiled.
// One of the clips that a run of the Timeline is made of (TimelineRun), for the curves of each.
// In the ticks of ClipCurve, counted from where the run starts.
struct ClipPiece {
    ClipId clip{};
    double from = 0.0; // the first of them, 0
    double start = 0.0; // where the clip itself does, which a crossfade may come before
};

struct ClipNode {
    ClipId id{};
    // An inactive clip does not play when launched (AUD-46).
    bool active = true;
    // The clip's own, or else the Project's (TR-11).
    LaunchQuantization launch_quantization = LaunchQuantization::none();
    LaunchMode launch_mode = LaunchMode::trigger;
    // Starts as far in as the clip it replaces is (GRID-36).
    bool legato = false;
    double velocity_to_volume = 0.0; // GRID-81
    std::variant<AudioClipNode, MidiClipNode> content;
    // Set once all of the track's clips are there (compile_next_actions()).
    NextActionNode next{};
    // On the Timeline only, if any of them has a curve.
    std::vector<ClipPiece> pieces{};
    // It is recorded into its Slot, or was just now: see there.
    std::shared_ptr<SlotRecording> recording{};

    // How loud a launch with that velocity, from 0 to 1, lets it be.
    [[nodiscard]] double level_at(double velocity) const noexcept EVENFLOW_REALTIME
    {
        return 1.0 - velocity_to_volume * (1.0 - velocity);
    }
};

class TimelineRuns;

// What a Track may play: the clips in its Slots, and what its Timeline has, if it has one.
struct TrackClips {
    std::span<const ClipNode> grid;
    const TimelineRuns* timeline = nullptr;
};

[[nodiscard]] const ClipNode* find_clip(std::span<const ClipNode> clips, ClipId id) noexcept
    EVENFLOW_REALTIME;
[[nodiscard]] const ClipNode* find_clip(const TrackClips& clips, ClipId id) noexcept
    EVENFLOW_REALTIME;
// The clip, if an edit left it playable.
[[nodiscard]] const ClipNode* find_active(std::span<const ClipNode> clips, ClipId id) noexcept
    EVENFLOW_REALTIME;

// The sound and the notes of one Track's clips, of which at most one plays at a time
// (GRID-2).
//
// In each block: begin_block(), then what starts and stops in it, in its order, then
// render_midi() for a MIDI Track, then render_audio(), in one call or several. `clips` are
// always the track's, in the graph being rendered: a clip is known by its id, so a newer
// graph (RT-2) carries the player over as it is.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class ClipPlayer {
public:
    // ---- What is decided for a block --------------------------------------------

    // A clip starting or stopping in the block begun, also for what it starts (TOOL-47):
    // on which frame of the block.
    struct Change {
        std::uint32_t frame = 0;
        bool starts = false; // else it stops
        Tick tick = 0;       // which that frame plays
        ClipId clip{};       // the one that starts,
        Into into{};         // and how far in
        TakeOver over{};     // from the one before it
        double velocity = 1.0; // of the launch
        // For a recording (REC-2): it is the Grid's, and not the Timeline's, and with it the
        // track goes back to that.
        bool grid = false;
        bool goes_back = false;
    };

    void begin_block() noexcept EVENFLOW_REALTIME;
    // Whether the block has room for one more change; what is beyond that is late.
    [[nodiscard]] bool has_room(std::size_t changes = 1) const noexcept
    {
        return change_count_ + changes <= max_changes;
    }
    // No earlier in the block than the change before it, and only while has_room() or as
    // the first.
    void change(const Change& change) noexcept EVENFLOW_REALTIME
    {
        changes_[change_count_++] = change;
    }
    // The clip playing is so many ticks after its start on the Timeline, as the block starts.
    void set_since(double ticks) noexcept EVENFLOW_REALTIME { since_ = ticks; }
    // Drops the changes from `frame` on, for others to come in their place.
    void drop_from(std::size_t frame) noexcept EVENFLOW_REALTIME
    {
        while (change_count_ > 0 && changes_[change_count_ - 1].frame >= frame) {
            --change_count_;
        }
    }
    // The clip playing goes on from there on the block's first frame, before all else.
    // That is `by` further, by the same measure.
    void nudge(const Into& into, double by) noexcept EVENFLOW_REALTIME
    {
        nudged_ = into;
        places_.nudge(into, by);
    }
    // Where that is, in the block begun, until its notes are rendered.
    [[nodiscard]] const std::optional<Into>& nudged() const noexcept { return nudged_; }
    // Those of the block begun, in their order.
    [[nodiscard]] std::span<const Change> changes() const noexcept EVENFLOW_REALTIME
    {
        return {changes_.data(), change_count_};
    }

    // A clip that starts soon after the block, for which it is got ready.
    struct Ahead {
        ClipId clip{};
        std::size_t lead = 0;  // frames from the end of the block until then
        // How the song goes there, if that is not as after the block and `lead`.
        std::optional<Pace> pace{};
        Into into{};           // how far in it starts
    };
    // Clips can be got ready side by side, each in a place of its own: what is next in the
    // Grid, and on the Timeline, and what is on that where the transport goes next, or will
    // start. Without one, what was got ready in that place
    // is dropped, unless it starts in the block.
    static constexpr std::size_t grid_place = 0;
    static constexpr std::size_t timeline_place = 1;
    static constexpr std::size_t jump_place = 2;
    void get_ready(const std::optional<Ahead>& ahead, std::size_t place = grid_place) noexcept
        EVENFLOW_REALTIME;
    // Drops what was got ready in the place, to do so anew, unless it starts in the block.
    void drop_ready(std::size_t place) noexcept EVENFLOW_REALTIME { get_ready(std::nullopt, place); }
    // Whether what is to be ready there is.
    [[nodiscard]] bool is_ready(std::size_t place) const noexcept
    {
        return !ahead_[place] || audio_.is_ready(place);
    }
    [[nodiscard]] std::uint32_t times_lacking() const noexcept EVENFLOW_REALTIME
    {
        return audio_.times_lacking();
    }
    void set_waits_for_disk(bool waits) noexcept EVENFLOW_REALTIME
    {
        audio_.set_waits_for_disk(waits);
    }
    // The same, of its sound alone, where that is played from the disk.
    [[nodiscard]] bool has_sound(std::size_t place) const noexcept EVENFLOW_REALTIME
    {
        return !ahead_[place] || (audio_.prepared(place) != ClipId{} && audio_.has_sound(place));
    }
    // Nothing is to be ready.
    void nothing_ahead() noexcept EVENFLOW_REALTIME;

    // ---- Between blocks -----------------------------------------------------------

    // The transport is `ticks` further on than it was about to be, or with a minus less far:
    // the clip playing plays on as if it were not (SYNC-12).
    void move(Tick ticks) noexcept EVENFLOW_REALTIME { midi_.move(ticks); }
    [[nodiscard]] const MidiPlayer& midi() const noexcept { return midi_; }
    // After an edit: goes on with `clips`, so that the clip playing takes up its new settings.
    // False if that is gone or no longer active; it is then to be stopped.
    [[nodiscard]] bool follow(const TrackClips& clips, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME;
    // The Track is gone: fades out its sound. Its notes are ended elsewhere.
    void fade_out(std::size_t fade_frames) noexcept EVENFLOW_REALTIME;

    // ---- Rendering ----------------------------------------------------------------

    // The Project's amount of groove now (GRV-4).
    void set_groove_amount(double amount) noexcept EVENFLOW_REALTIME
    {
        midi_.set_groove_amount(amount);
    }
    // A MIDI Track's notes of the whole block.
    void render_midi(const TransportBlock& block, const TrackClips& clips,
                     BlockNotes& out) noexcept EVENFLOW_REALTIME;
    // Adds the next `frames` frames of an Audio Track's clips to `left` and
    // `right` (see AudioPlayer::render()). The next call can be for up to `next_frames`, if that
    // is more: these may be the last few of a block that was cut.
    void render_audio(const TrackClips& clips, double* left, double* right,
                      std::size_t frames, std::size_t fade_frames, const Pace& pace,
                      std::size_t next_frames = 0) noexcept EVENFLOW_REALTIME;
    // What that left to do before the next call (see AudioPlayer::steps_left()).
    std::size_t steps_left(std::span<Stretcher*> into) const noexcept EVENFLOW_REALTIME
    {
        return audio_.steps_left(into);
    }

    // ---- What plays ---------------------------------------------------------------

    // Nothing sounds, and nothing starts in the block begun or so soon after it
    // that it must be got ready: render_audio() would do nothing (SIG-3).
    [[nodiscard]] bool idle() const noexcept
    {
        return next_change_ == change_count_ && is_ready(grid_place) && is_ready(timeline_place)
               && is_ready(jump_place) && audio_.idle();
    }
    // The clip playing (not one fading out).
    [[nodiscard]] std::optional<ClipId> playing() const noexcept EVENFLOW_REALTIME;
    // Where in it that is: in ticks, or an audio clip that is not stretched in frames of its
    // file.
    [[nodiscard]] double place() const noexcept EVENFLOW_REALTIME
    {
        return midi_.is_playing() ? static_cast<double>(midi_.place()) : audio_.place();
    }
    // For such an audio clip: the frame of its file after the last one that plays.
    [[nodiscard]] std::int64_t end_frame() const noexcept
    {
        return static_cast<std::int64_t>(audio_.playing().end);
    }
    [[nodiscard]] std::int64_t frames_left() const noexcept
    {
        return end_frame() - static_cast<std::int64_t>(audio_.playing().position);
    }
    // What it had come to when the block began: which clip, and place().
    struct Reached {
        ClipId clip{};
        double place = 0.0;
    };
    [[nodiscard]] const std::optional<Reached>& reached() const noexcept { return reached_; }
    // Where it is in its clip in the `frames` frames from `first`: see ClipPlaces::parts().
    [[nodiscard]] std::span<const ClipPart>
    parts(const TransportBlock& block, const TrackClips& clips, std::size_t first,
          std::size_t frames, double seconds_per_frame, std::span<ClipPart> into) noexcept
        EVENFLOW_REALTIME
    {
        return places_.parts(*this, block, clips, first, frames, seconds_per_frame, into);
    }
    // How far the clip playing is through the part that plays (AUD-40, MID-10),
    // from its start marker to its end, or with a loop to the loop's end: 0 to
    // 1, and 0 while none plays.
    [[nodiscard]] double progress(const TrackClips& clips) const noexcept
        EVENFLOW_REALTIME;

private:
    // The shortest step there is between launches, a 1/32 triplet at 999 BPM, is 5 ms: more
    // than a block of 8192 frames at 48 kHz holds.
    static constexpr std::size_t max_changes = 48;

    AudioPlayer audio_; // idle on a MIDI Track
    MidiPlayer midi_;   // idle on an Audio Track
    // Of the transport since it started, and the tick it is at next unless it jumps (NOTE-6).
    std::uint64_t jumps_ = 0;
    std::optional<Tick> goes_on_at_;
    ClipPlaces places_;
    std::optional<Reached> reached_{};
    std::optional<Into> nudged_{};
    std::optional<double> since_{};
    double velocity_ = 1.0; // with which the clip playing was launched
    std::size_t rendered_ = 0; // frames of the block
    std::array<std::optional<Ahead>, AudioPlayer::most_prepared> ahead_{};
    std::array<Change, max_changes> changes_{};
    std::size_t change_count_ = 0;
    std::size_t next_change_ = 0; // the first of them yet to be made
};

} // namespace evenflow::engine
