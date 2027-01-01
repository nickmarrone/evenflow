// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a Track plays, Audio or MIDI: TimelineFollower decides while it is with its Timeline,
// TrackLaunches while it is with the Grid (GRID-60), and ClipPlayer plays.

#include "clip_player.hpp"
#include "pace.hpp"
#include "timeline_follower.hpp"
#include "timeline_runs.hpp"
#include "track_launches.hpp"

#include <evenflow/engine/recording.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>

namespace evenflow::engine {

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
    // What the user and the Scenes ask for: see TrackLaunches.
    void launch(const ClipNode& clip, std::optional<Tick> asked,
                const LaunchQuantization& quantization,
                std::optional<Tempo> tempo = std::nullopt, double velocity = 1.0) noexcept
        EVENFLOW_REALTIME
    {
        launches_.launch(clip, asked, quantization, tempo, velocity);
    }
    void launch_from(const ClipNode& clip, std::optional<Tick> asked,
                     const LaunchQuantization& quantization, double place) noexcept
        EVENFLOW_REALTIME
    {
        launches_.launch_from(clip, asked, quantization, place);
    }
    void nudge(int steps, const LaunchQuantization& quantization) noexcept EVENFLOW_REALTIME
    {
        launches_.nudge(steps, quantization, sound_);
    }
    void stop(std::optional<Tick> asked, const LaunchQuantization& quantization) noexcept
        EVENFLOW_REALTIME
    {
        launches_.stop(asked, quantization);
    }
    void go_back(std::optional<Tick> asked, const LaunchQuantization& quantization) noexcept
        EVENFLOW_REALTIME
    {
        launches_.go_back(asked, quantization);
    }
    // While the transport is stopped (GRID-63).
    void change_to(bool grid) noexcept EVENFLOW_REALTIME { launches_.change_to(grid); }
    void come(const ClipNode* clip, Tick tick, std::optional<Tempo> tempo) noexcept
        EVENFLOW_REALTIME
    {
        launches_.come(clip, tick, tempo);
    }
    void cancel() noexcept EVENFLOW_REALTIME { launches_.cancel(); }
    void press(const ClipNode& clip, std::optional<Tick> asked, double velocity = 1.0) noexcept
        EVENFLOW_REALTIME
    {
        launches_.press(clip, asked, sound_, velocity);
    }
    void release(const ClipNode& clip, std::optional<Tick> asked) noexcept EVENFLOW_REALTIME
    {
        launches_.release(clip, asked, sound_);
    }

    // First in each block: a clip that played stops if the transport did, and goes
    // on if the song position moved under it (SYNC-12).
    void follow_transport(const TransportBlock& block) noexcept EVENFLOW_REALTIME
    {
        if (block.moved() != 0) {
            sound_.move(block.moved());
        }
        launches_.follow_transport(block);
    }
    // A part of that, and all there is to do before the rest of a block that a Scene's time
    // signature splits (TR-13).
    void follow_meter(const TransportBlock& block) noexcept EVENFLOW_REALTIME
    {
        launches_.follow_meter(block);
    }
    // After an edit: goes on with `clips`. The clip playing takes up its new
    // settings, or stops if it is gone or no longer active; a launch of such a
    // clip that waits is dropped.
    void follow(const TrackClips& clips, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
    {
        launches_.follow(clips.grid);
        if (!sound_.follow(clips, fade_frames) && launches_.has_track()) {
            launches_.stop_now();
        }
        timeline_.look_again();
    }
    // Its notes have been ended elsewhere: forgets what plays, but not whether the track is
    // with the Grid.
    void forget() noexcept EVENFLOW_REALTIME
    {
        launches_.reset();
        timeline_ = {};
        sound_ = {};
    }
    // The Track is gone: fades out its sound. Its notes are ended elsewhere.
    void fade_out(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
    {
        sound_.fade_out(fade_frames);
        launches_.leave_recording();
        launches_ = {};
        timeline_ = {};
    }

    // `frame` is the device's on which the block begins.
    void begin_block(const TransportBlock& block, const TrackClips& clips,
                     std::uint64_t frame = 0) noexcept EVENFLOW_REALTIME
    {
        sound_.begin_block();
        had_grid_ = launches_.has_track();
        const bool follows = clips.timeline != nullptr && !launches_.has_track();
        if (follows) {
            timeline_.begin_block(block, *clips.timeline, sound_);
        }
        launches_.begin_block(block, clips.grid, sound_, timeline_, clips.timeline, frame);
        drop_recordings(clips.grid);
        if (follows && !launches_.has_track()) {
            TimelineFollower::look_ahead(block, *clips.timeline, sound_);
        } else {
            sound_.get_ready(std::nullopt, ClipPlayer::timeline_place);
        }
    }
    // The recordings into its Slots that were launched, and now neither wait nor began, or are
    // not to.
    void drop_recordings(std::span<const ClipNode> clips) noexcept EVENFLOW_REALTIME
    {
        for (const ClipNode& clip : clips) {
            if (SlotRecording* const recording = clip.recording.get();
                recording != nullptr && recording->asked
                && recording->state() == SlotRecording::State::waits
                && (!launches_.waits_to_record(*recording) || recording->stops())) {
                if (recording->stops()) {
                    launches_.cancel();
                }
                recording->drop();
            }
        }
    }
    [[nodiscard]] bool records_into_slot() const noexcept { return launches_.records(); }
    // The device goes: one is over.
    void leave_recording() noexcept EVENFLOW_REALTIME { launches_.leave_recording(); }
    // Then gets ready what the Timeline has at `at`, to which the transport goes in `lead`
    // frames, or where it stands (TR-15); nothing without. `anew` if that has changed.
    void prepare_at(const std::optional<TickPosition>& at, const SongRate& rate, const std::optional<LoopRange>& loop,
                    std::size_t lead, bool anew, const TrackClips& clips) noexcept EVENFLOW_REALTIME
    {
        if (anew) {
            sound_.drop_ready(ClipPlayer::jump_place);
        }
        if (at && clips.timeline != nullptr && !launches_.has_track()) {
            TimelineFollower::look_to(*at, rate, loop, lead, *clips.timeline, sound_);
        } else {
            sound_.get_ready(std::nullopt, ClipPlayer::jump_place);
        }
        goes_back_ = std::nullopt;
    }
    // Instead of that, after `block`, when the Track is with the Grid: gets ready what the
    // Timeline has where the Track goes back to it, if it will. False if it will not.
    bool prepare_back(const TransportBlock& block, const TrackClips& clips) noexcept
        EVENFLOW_REALTIME
    {
        const std::optional<Tick> tick = launches_.goes_back_at();
        if (!tick || !block.playing() || clips.timeline == nullptr) {
            return false;
        }
        const std::int64_t frames =
            std::max<std::int64_t>(block.along().samples_until(block.start(), *tick,
                                                               preparation_frames + block.frames()),
                                   0);
        const std::int64_t left = std::max<std::int64_t>(frames - block.frames(), 0);
        if (left >= preparation_frames) {
            return false;
        }
        if (goes_back_ != tick) {
            goes_back_ = tick;
            sound_.drop_ready(ClipPlayer::jump_place);
        }
        TimelineFollower::look_to(block.along().advance(block.start(), frames), block.along(),
                                  block.loop(), static_cast<std::size_t>(left), *clips.timeline, sound_);
        return true;
    }
    // Whether that takes some time, and whether it is done.
    [[nodiscard]] bool takes_time_at(Tick tick, const TrackClips& clips) const noexcept
        EVENFLOW_REALTIME
    {
        return clips.timeline != nullptr && !launches_.has_track()
               && TimelineFollower::takes_time(*clips.timeline, tick);
    }
    [[nodiscard]] bool plays_from_disk_at(Tick tick, const TrackClips& clips) const noexcept
        EVENFLOW_REALTIME
    {
        return clips.timeline != nullptr && !launches_.has_track()
               && TimelineFollower::plays_from_disk(*clips.timeline, tick);
    }
    [[nodiscard]] bool is_prepared() const noexcept
    {
        return sound_.is_ready(ClipPlayer::jump_place);
    }
    // Whether its sound has begun to lack what the disk did not bring in time (DSK-5) since this
    // was last asked.
    [[nodiscard]] bool take_lacking() noexcept EVENFLOW_REALTIME
    {
        return std::exchange(told_lacking_, sound_.times_lacking()) != sound_.times_lacking();
    }
    void set_waits_for_disk(bool waits) noexcept EVENFLOW_REALTIME
    {
        sound_.set_waits_for_disk(waits);
    }
    // Whether what it plays first there has come from the disk, if it is played from there.
    [[nodiscard]] bool has_sound_there() const noexcept EVENFLOW_REALTIME
    {
        return sound_.has_sound(ClipPlayer::jump_place);
    }
    // Tells `tell` what the Track does in the block begun, for a recording (REC-2): with `anew`
    // also how it is as that begins.
    template <class Tell>
    void record(const TransportBlock& block, const TrackClips& clips, TrackId track, bool anew,
                const Tell& tell) const noexcept EVENFLOW_REALTIME
    {
        using Kind = RecordedEvent::Kind;
        const double seconds = 1.0 / static_cast<double>(block.rate().sample_rate());
        const auto place_of = [&](ClipId clip, double ticks, double frames) noexcept
            EVENFLOW_REALTIME {
                const ClipNode* const node = find_clip(clips.grid, clip);
                const auto* const audio =
                    node != nullptr ? std::get_if<AudioClipNode>(&node->content) : nullptr;
                return audio != nullptr && audio->settings.stretch == nullptr ? frames * seconds
                                                                              : ticks;
            };
        bool grid = had_grid_;
        if (grid && anew) {
            tell({.kind = Kind::with_grid, .tick = block.first_tick(), .track = track});
            if (const auto& reached = sound_.reached()) {
                tell({.kind = Kind::goes_on,
                      .tick = block.first_tick(),
                      .track = track,
                      .clip = reached->clip,
                      .place = place_of(reached->clip, reached->place, reached->place)});
            }
        }
        if (const auto& nudged = sound_.nudged(); grid && nudged && sound_.playing()) {
            tell({.kind = Kind::starts,
                  .tick = block.first_tick(),
                  .track = track,
                  .clip = *sound_.playing(),
                  .place = place_of(*sound_.playing(), nudged->ticks,
                                    static_cast<double>(nudged->frames))});
        }
        for (const ClipPlayer::Change& change : sound_.changes()) {
            if (!change.grid) {
                continue;
            }
            if (!grid) {
                tell({.kind = Kind::with_grid, .tick = change.tick, .track = track});
            }
            grid = !change.goes_back;
            tell({.kind = change.goes_back ? Kind::with_timeline
                          : change.starts  ? Kind::starts
                                           : Kind::stops,
                  .tick = change.tick,
                  .track = track,
                  .clip = change.clip,
                  .place = place_of(change.clip, change.into.ticks,
                                    static_cast<double>(change.into.frames))});
        }
    }
    // See ClipPlayer.
    void set_groove_amount(double amount) noexcept EVENFLOW_REALTIME
    {
        sound_.set_groove_amount(amount);
    }
    void render_midi(const TransportBlock& block, const TrackClips& clips,
                     BlockNotes& out) noexcept EVENFLOW_REALTIME
    {
        sound_.render_midi(block, clips, out);
    }
    void render_audio(const TrackClips& clips, double* left, double* right,
                      std::size_t frames, std::size_t fade_frames, const Pace& pace,
                      std::size_t next_frames = 0) noexcept EVENFLOW_REALTIME
    {
        sound_.render_audio(clips, left, right, frames, fade_frames, pace, next_frames);
    }
    std::size_t steps_left(std::span<Stretcher*> into) const noexcept EVENFLOW_REALTIME
    {
        return sound_.steps_left(into);
    }
    [[nodiscard]] std::span<const ClipPlayer::Change> changes() const noexcept EVENFLOW_REALTIME
    {
        return sound_.changes();
    }

    // See ClipPlayer.
    [[nodiscard]] std::span<const ClipPart>
    parts(const TransportBlock& block, const TrackClips& clips, std::size_t first,
          std::size_t frames, double seconds_per_frame, std::span<ClipPart> into) noexcept
        EVENFLOW_REALTIME
    {
        return sound_.parts(block, clips, first, frames, seconds_per_frame, into);
    }

    // For the UI: what plays, what waits, and how long after the block begun it comes.
    [[nodiscard]] bool idle() const noexcept { return sound_.idle(); }
    [[nodiscard]] std::optional<ClipId> playing() const noexcept EVENFLOW_REALTIME
    {
        return sound_.playing();
    }
    [[nodiscard]] double progress(const TrackClips& clips) const noexcept EVENFLOW_REALTIME
    {
        return sound_.progress(clips);
    }
    [[nodiscard]] std::optional<ClipId> pending() const noexcept EVENFLOW_REALTIME
    {
        return launches_.pending();
    }
    [[nodiscard]] bool stop_waits() const noexcept { return launches_.stop_waits(); }
    [[nodiscard]] std::optional<Tick> next_left() const noexcept { return launches_.next_left(); }
    [[nodiscard]] std::optional<Tick> pending_left() const noexcept EVENFLOW_REALTIME
    {
        return launches_.pending_left();
    }
    [[nodiscard]] std::optional<Tick> stop_left() const noexcept EVENFLOW_REALTIME
    {
        // With nothing to stop, it makes no difference.
        return playing() ? launches_.stop_left() : std::nullopt;
    }

    // Whether the Track is with the Grid (GRID-60), and how long it is until it goes back to
    // its Timeline, if that waits.
    [[nodiscard]] bool with_grid() const noexcept { return launches_.has_track(); }
    // The notes of the clip that plays.
    [[nodiscard]] const MidiPlayer& midi() const noexcept { return sound_.midi(); }
    // The frame of the block begun from which it is, if it was not before in that block.
    [[nodiscard]] std::optional<std::size_t> changed_at() const noexcept
    {
        return launches_.changed_at();
    }
    [[nodiscard]] std::optional<Tick> back_left() const noexcept { return launches_.back_left(); }

private:
    // How long before it goes back what the Timeline has there is got ready.
    static constexpr std::int64_t preparation_frames = 24'000;

    TrackLaunches launches_;
    TimelineFollower timeline_;
    ClipPlayer sound_;
    std::optional<Tick> goes_back_{}; // the tick that something is ready for
    bool had_grid_ = false;            // as the block began
    std::uint32_t told_lacking_ = 0;   // take_lacking()
};
static_assert(std::is_trivially_copyable_v<TrackPlayer>);

} // namespace evenflow::engine
