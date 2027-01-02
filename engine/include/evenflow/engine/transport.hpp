// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/incoming_clock.hpp>
#include <evenflow/engine/shared_beat.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <optional>

namespace evenflow::engine {

// What the transport did over one block of audio: whether it played, where
// it was, at what rate, and which ticks' events fall in the block. Everything
// that places events in time (clip launches, notes, clock pulses) asks it on
// which sample a tick sounds.
//
// While playing, consecutive blocks own consecutive, non-overlapping tick
// ranges, so every tick sounds exactly once; stopping and playing again
// skips nothing. While stopped, the range is empty.
class TransportBlock {
public:
    // What is new in a block, besides the time that passes.
    struct Events {
        bool starts = false;
        std::uint32_t lead_in = 0;
        bool halts = false;
        Tick moved = 0;
        bool launches_wait = false;
        bool loses_clock = false;
    };

    // What there is of a count-in (REC-19) in the block, in ticks from where it begins.
    struct CountIn {
        TickPosition start{}; // of the block's first sample
        Tick first_tick = 0;  // as those of the block
        Tick end_tick = 0;
        Tick length = 0; // of all of it
    };

    constexpr TransportBlock(bool playing, TickPosition start, TickRate rate,
                             std::uint32_t frames, Tick first_tick, Tick end_tick,
                             const Events& events, const Meter& meter = {},
                             const std::optional<LoopRange>& loop = {},
                             const TempoMap* song = nullptr,
                             const std::optional<CountIn>& count_in = {}) noexcept
        : playing_(playing), start_(start), rate_(rate), frames_(frames),
          first_tick_(first_tick), end_tick_(end_tick), events_(events),
          meter_(meter), loop_(loop), song_(song), count_in_(count_in)
    {
    }

    [[nodiscard]] constexpr bool playing() const noexcept { return playing_; }
    // Whether playing starts in this block: from a stop, or from another song
    // position than the one the last block led to (CV-32).
    [[nodiscard]] constexpr bool starts() const noexcept { return events_.starts; }
    // The sample it starts on: the first, unless an incoming clock says when
    // (SYNC-12). Until then nothing sounds, and the position is that much before
    // the one it starts from, so it may be before tick 0.
    [[nodiscard]] constexpr std::uint32_t lead_in() const noexcept { return events_.lead_in; }
    // Whether what the last block played has stopped, even if this one plays again.
    [[nodiscard]] constexpr bool halts() const noexcept { return events_.halts; }
    // How many ticks later, or with a minus earlier, the song position is than the
    // last block led to, while what plays goes on (SYNC-12).
    [[nodiscard]] constexpr Tick moved() const noexcept { return events_.moved; }
    // While it is counted in, for which it does not play yet.
    [[nodiscard]] constexpr const std::optional<CountIn>& count_in() const noexcept
    {
        return count_in_;
    }
    // Whether launches wait, the transport being stopped, for the incoming clock to
    // start (TR-3), or for the count-in to be over.
    [[nodiscard]] constexpr bool launches_wait() const noexcept { return events_.launches_wait; }
    // Whether the clock followed has now been gone for a second (SYNC-13). Told once.
    [[nodiscard]] constexpr bool loses_clock() const noexcept { return events_.loses_clock; }
    // The position of the block's first sample.
    [[nodiscard]] constexpr TickPosition start() const noexcept { return start_; }
    // The sample rate and tempo for the whole block.
    [[nodiscard]] constexpr TickRate rate() const noexcept { return rate_; }
    // The same, and as it goes on from there: along the song where that changes its tempo
    // (TMP-1), if it is the song's tempo that counts.
    [[nodiscard]] constexpr SongRate along() const noexcept { return {rate_, song_}; }
    [[nodiscard]] constexpr const TempoMap* song() const noexcept { return song_; }
    [[nodiscard]] constexpr std::uint32_t frames() const noexcept { return frames_; }
    // The bars, for the whole block (TR-13).
    [[nodiscard]] constexpr const Meter& meter() const noexcept { return meter_; }
    // The loop range that it will go round in, if it plays on: none if that is off, or if the
    // transport came from after its end (TR-19).
    [[nodiscard]] constexpr const std::optional<LoopRange>& loop() const noexcept { return loop_; }

    // The ticks whose events sound in this block: first_tick() <= t < end_tick().
    [[nodiscard]] constexpr Tick first_tick() const noexcept { return first_tick_; }
    [[nodiscard]] constexpr Tick end_tick() const noexcept { return end_tick_; }
    [[nodiscard]] constexpr bool contains(Tick t) const noexcept
    {
        return first_tick_ <= t && t < end_tick_;
    }

    // The sample within the block on which an event at tick t sounds: the
    // first sample whose position is at or after t (TR-6). t must be one of
    // this block's ticks (contains(t)).
    [[nodiscard]] std::uint32_t sample_offset(Tick t) const noexcept
    {
        return static_cast<std::uint32_t>(rate_.samples_until(start_, t));
    }
    // The first tick of this block from that frame on, less than a millisecond later; the one
    // after the block if it has no more.
    [[nodiscard]] Tick tick_from(std::uint32_t frame) const noexcept
    {
        const TickPosition there = rate_.advance(start_, frame);
        return std::max(first_tick(), there.tick + (there.fraction > 0 ? 1 : 0));
    }

private:
    bool playing_;
    TickPosition start_;
    TickRate rate_;
    std::uint32_t frames_;
    Tick first_tick_;
    Tick end_tick_;
    Events events_;
    Meter meter_;
    std::optional<LoopRange> loop_;
    const TempoMap* song_;
    std::optional<CountIn> count_in_;
};

// The transport as last reported by the audio thread, for display. The
// fields are read separately, so they may come from consecutive blocks.
struct TransportState {
    bool playing = false;
    Tick tick = 0; // the whole tick of the next block's first sample
    Tempo tempo;
    Meter meter;
    // Plays on without the clock it followed (SYNC-13).
    bool clock_lost = false;
    // Held against the changes of the song (TMP-11).
    bool tempo_held = false;
    bool time_signature_held = false;
    // Where it is to go from a boundary on, and that boundary (TLN-15); none if nowhere.
    std::optional<Tick> goes_to{};
    Tick leaves_at = 0;
    // How many bars of the count-in are left, the one that is counted too; 0 without one.
    int count_in = 0;
};

// What the UI thread asks of a Transport.
struct TransportCommand {
    enum class Kind : std::uint8_t { play, play_for_launch, stop, locate, go, stay };
    Kind kind = Kind::play;
    Tick tick = 0; // to locate or go to
    LaunchQuantization quantization{}; // of when it goes
};

// The one transport that drives the Project (TR-1): play, stop, the musical
// position and the tempo.
//
// The UI thread (one thread at a time: there is a single producer) sends
// play and stop as commands through a lock-free queue, and the tempo through
// an atomic; the audio thread applies them at the start of its next block,
// so they take effect at once (TR-4) without locks (RT-1). The audio thread
// reports back through atomics, read with state().
//
// With a clock source, its messages start, stop and place the transport too
// (SYNC-12), and while it plays the transport keeps in time with the source's
// clocks, not only at their tempo: it plays a little faster or slower whenever it
// is more than a millisecond off. Played on its own, it keeps in time with
// whichever clock is nearest.
class Transport {
public:
    Transport() = default;
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;
    Transport(Transport&&) = delete;
    Transport& operator=(Transport&&) = delete;
    ~Transport() = default;

    // ---- UI thread ----------------------------------------------------------

    // Starts playing from the current position. Returns false if too many
    // commands are already waiting for the audio thread (nothing is sent).
    bool play() noexcept;
    // The same for a launch (TR-3). With a clock source that does not play, it
    // starts when that does (SYNC-12), unless stop() comes first.
    bool play_for_launch() noexcept;
    // Halts playback where it is; while already stopped, returns the position to where it was
    // last located to or started from, and from there to tick 0 (TR-2, TR-21). Each call is
    // one command: two calls before the next block still stop and then return. Returns false if too
    // many commands are waiting (nothing is sent).
    bool stop() noexcept;
    // Goes to a tick from 0 on (TR-15): at once while the transport is stopped, and while it
    // plays when the audio thread says so (jump_now()). A later one takes its place. Returns
    // false as play() does.
    bool locate(Tick tick) noexcept;
    // The same, but while it plays on the next boundary of `quantization` (TLN-15): that sample
    // is the first of the new place, whatever is ready there. The end of the loop range is a
    // boundary too, or the transport might never come to one. With None it locates.
    bool go(Tick tick, const LaunchQuantization& quantization) noexcept;
    // It does not go anywhere after all.
    bool stay() noexcept;
    // Sets the tempo (TR-4). Only the latest value set before a block counts.
    void set_tempo(Tempo tempo) noexcept;
    // Sets the time signature (TR-5), in the same way. One that differs starts a new bar
    // at once if the transport runs (TR-13).
    void set_time_signature(const TimeSignature& signature) noexcept;
    // Where the song has changes of the tempo or of the time signature, these take its place
    // from now on (TMP-11), until they are released. A held time signature that differs starts
    // a new bar as set_time_signature() does.
    void hold_tempo(Tempo tempo) noexcept;
    void hold_time_signature(const TimeSignature& signature) noexcept;
    void release_tempo() noexcept { held_tempo_.store(0, std::memory_order_relaxed); }
    void release_time_signature() noexcept
    {
        held_signature_.store(0, std::memory_order_relaxed);
    }

    // Any thread.
    [[nodiscard]] TransportState state() const noexcept;

    // ---- Off the audio thread, while no block is being processed -----------

    // Sets the sample rate (> 0) for the blocks that follow. The musical
    // position is kept, its fraction rescaled to the new rate.
    void prepare(std::uint32_t sample_rate) noexcept;

    // ---- Audio thread --------------------------------------------------------

    // Applies the commands and tempo sent since the last block, then plays (or
    // not) `frames` samples, advancing the position. `clock` is the clock source,
    // if there is one, after it took the same block. Its tempo counts in place of
    // the one set, which stays for when there is none (SYNC-10). Returns what
    // happened over the block. Never allocates, locks or waits (RT-1).
    [[nodiscard]] TransportBlock process(std::uint32_t frames,
                                         const IncomingClock* clock = nullptr) noexcept
        EVENFLOW_REALTIME;

    // Before process(): the beat shared with others, as the block to come has it (SYNC-20), or
    // null. Only without a clock source. Playing then starts where it is as far into the shared
    // bar as the position is into its own, and stays in time. A tempo from the others takes the
    // place of the Project's, or is held against the song's.
    void share(const SharedBeat* shared) noexcept EVENFLOW_REALTIME { shared_ = shared; }
    // After process(): what the others are to hear of. A tempo that is not theirs,
    [[nodiscard]] std::optional<Tempo> gives_tempo() const noexcept EVENFLOW_REALTIME
    {
        return gives_tempo_;
    }
    // that playing started in the block, with nobody else there, on that frame, so many ticks
    // into a shared bar,
    struct SharedStart {
        std::uint32_t frame = 0;
        Tick into_bar = 0;
    };
    [[nodiscard]] std::optional<SharedStart> gives_beat() const noexcept EVENFLOW_REALTIME
    {
        return gives_beat_;
    }
    // and what the Project's tempo is from now on, as one of them has changed it.
    [[nodiscard]] std::optional<Tempo> took_tempo() const noexcept EVENFLOW_REALTIME
    {
        return took_tempo_;
    }

    // Before process(): the block it starts is one in which the transport has stopped, where
    // it is, whatever was asked of it before (TR-14). A clock source starts it again only
    // with its next start.
    void stop_at_once() noexcept EVENFLOW_REALTIME { stops_at_once_ = true; }

    // Before process(): the user plays, on that frame of the block it starts, or as soon as a
    // clock or a count-in lets it (MAP-9). Nothing if it plays.
    void play_at(std::uint32_t frame) noexcept EVENFLOW_REALTIME
    {
        plays_at_ = frame;
        plays_for_launch_ = false;
    }
    // The same as play_for_launch(), on that frame.
    void play_for_launch_at(std::uint32_t frame) noexcept EVENFLOW_REALTIME
    {
        plays_at_ = frame;
        plays_for_launch_ = true;
    }
    [[nodiscard]] bool playing() const noexcept EVENFLOW_REALTIME { return playing_; }
    // Whether it plays, is counted in, or waits for the clock to play.
    [[nodiscard]] bool runs() const noexcept EVENFLOW_REALTIME
    {
        return playing_ || count_in_.has_value() || waits_ != Waits::no;
    }

    // Before process(): how many bars are counted in when it is started from standing, 0 for
    // none (REC-19). It stands meanwhile, and launches wait. There is no count-in while a clock
    // is followed.
    void set_count_in(int bars) noexcept EVENFLOW_REALTIME { count_in_bars_ = bars; }
    // Whether the count-in is over within `block`, which it has just returned. There the block
    // is to end, with end_count_in(), and process_rest() then plays.
    [[nodiscard]] static bool count_in_ends(const TransportBlock& block) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] TransportBlock end_count_in(const TransportBlock& block) noexcept
        EVENFLOW_REALTIME;

    // After end_before(): the rest of the block has it stopped there, by itself.
    void stop_here() noexcept EVENFLOW_REALTIME { halt(); }

    // The range to go round in, from here on (TR-18), which does nothing while a clock is
    // followed (SYNC-15). The end of the range is where a block ends too: when end_before()
    // has been called for it, go_round() is, and process_rest().
    void set_loop(const std::optional<LoopRange>& range) noexcept EVENFLOW_REALTIME
    {
        loop_ = range;
    }
    void go_round() noexcept EVENFLOW_REALTIME;

    // Before process(): the tempos and time signatures of the song (TMP-1, TMP-8), which must
    // stay until the next call. Where there is more than the first of a kind, it is as the
    // song has it at each place, and what is set or changed is not heard.
    void set_song(const TempoMap* song) noexcept EVENFLOW_REALTIME { song_ = song; }
    // Where in `block`, which it has just returned, the song has another tempo or time
    // signature than where it starts: there the block is to end (TMP-3), with end_before()
    // and process_rest().
    [[nodiscard]] std::optional<Tick> next_change(const TransportBlock& block) const noexcept
        EVENFLOW_REALTIME;

    // What a Scene or the user has set, where it is that which the block just processed has:
    // none while the song's own changes count or, for the tempo, a clock source's.
    [[nodiscard]] std::optional<Tempo> set_by_hand() const noexcept EVENFLOW_REALTIME
    {
        return follows_ || tempo_of_song() ? std::nullopt : std::optional(tempo_);
    }
    [[nodiscard]] std::optional<TimeSignature> signature_set_by_hand() const noexcept
        EVENFLOW_REALTIME
    {
        return bars_of_song() ? std::nullopt : std::optional(meter_.signature);
    }

    // Where in `block`, which it has just returned, it goes to another place (TLN-15); there
    // the block is to end, with end_before(), arrive() and process_rest(). leaves_at() is the
    // same whether in the block or after it.
    [[nodiscard]] std::optional<Tick> leaves_in(const TransportBlock& block) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] std::optional<Tick> leaves_at() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::optional<Tick> goes_to() const noexcept EVENFLOW_REALTIME
    {
        return going_ ? std::optional(going_->to) : std::nullopt;
    }
    void arrive() noexcept EVENFLOW_REALTIME;
    // The tick it has played from without a jump or a round of the loop.
    [[nodiscard]] Tick came_from() const noexcept EVENFLOW_REALTIME { return came_from_; }

    // Where it is to go while it plays, until jump_now().
    [[nodiscard]] std::optional<Tick> jump_waits() const noexcept { return jump_to_; }
    // Before process(): the block it starts plays from there, its first sample on that tick.
    // To what plays, the song position has moved(). Nothing if none waits.
    void jump_now() noexcept EVENFLOW_REALTIME { jumps_now_ = true; }

    // A tempo or a time signature that comes in the middle of a block, as a Scene's does
    // (GRID-45), ends the block there: the rest is a block of its own, which process_rest()
    // plays. `block` is what process() has just returned, and holds `tick`. With no frames
    // before `tick`, change() may follow, and process_rest() then plays the whole block, with
    // what happened in it.
    [[nodiscard]] TransportBlock end_before(const TransportBlock& block, Tick tick) noexcept
        EVENFLOW_REALTIME;
    // Sets them from here on, as though the user had, with a new bar if the time signature
    // differs; where the song has changes of them, they are held against it (TMP-11). Without
    // a clock source only, for the tempo. Returns whether the tempo is the Project's from now
    // on.
    bool change(std::optional<Tempo> tempo, const std::optional<TimeSignature>& signature) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] TransportBlock process_rest(std::uint32_t frames) noexcept EVENFLOW_REALTIME;

private:
    using Command = TransportCommand;

    void apply(const Command& command, const IncomingClock* clock) noexcept EVENFLOW_REALTIME;
    // Starts where the clock source is, if that plays, or else from the position.
    void start_playing(const IncomingClock* clock) noexcept EVENFLOW_REALTIME;
    // The same after the count-in.
    void begin_playing() noexcept EVENFLOW_REALTIME;
    void halt() noexcept EVENFLOW_REALTIME;
    void jump() noexcept EVENFLOW_REALTIME;
    // The boundary from which it goes elsewhere, `first_tick` being the next one to sound.
    [[nodiscard]] Tick boundary_from(Tick first_tick, const Meter& meter) const noexcept
        EVENFLOW_REALTIME;
    // From `position`, with its ticks yet to sound.
    void place(TickPosition position) noexcept EVENFLOW_REALTIME;
    // What the clock source did in this block.
    void obey(const IncomingClock& clock) noexcept EVENFLOW_REALTIME;
    void obey_modular(const IncomingClock& clock) noexcept EVENFLOW_REALTIME;
    // Playing starts at `tick`, on that frame of the block.
    void start_within(std::uint32_t frame, Tick tick) noexcept EVENFLOW_REALTIME;
    // While it plays: elsewhere from the block's first sample on.
    void move_by(Tick ticks) noexcept EVENFLOW_REALTIME;
    // The tempo that keeps in time with the clock source, whose own is `tempo`.
    [[nodiscard]] Tempo keep_in_time(const IncomingClock* clock, Tempo tempo,
                                     std::uint32_t frames) noexcept EVENFLOW_REALTIME;
    // The same with the shared beat.
    [[nodiscard]] Tempo keep_with_others(Tempo tempo, std::uint32_t frames) noexcept
        EVENFLOW_REALTIME;
    // Takes the others' tempo, or has ours to give.
    void take_shared_tempo() noexcept EVENFLOW_REALTIME;
    void give_tempo() noexcept EVENFLOW_REALTIME;
    // What the others did, and whether the moment to start has come.
    void obey_others(std::uint32_t frames) noexcept EVENFLOW_REALTIME;
    void wait_for_bar(double from) noexcept EVENFLOW_REALTIME;
    // How far the position is into a shared bar.
    [[nodiscard]] Tick into_shared_bar() const noexcept EVENFLOW_REALTIME;
    // `tempo`, a little faster or slower to make up so many seconds.
    [[nodiscard]] Tempo catch_up(Tempo tempo, double seconds, std::uint32_t frames) const noexcept
        EVENFLOW_REALTIME;
    // How many ticks the transport is behind the clock source.
    [[nodiscard]] double behind(const IncomingClock::Position& source) const noexcept
        EVENFLOW_REALTIME;
    void publish(Tempo tempo) noexcept EVENFLOW_REALTIME;
    // Takes tempo and bars from the song, where that has changes.
    void follow_song() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool tempo_of_song() const noexcept EVENFLOW_REALTIME
    {
        return song_ != nullptr && song_->changes_tempo() && !follows_ && taken_held_tempo_ == 0;
    }
    [[nodiscard]] bool bars_of_song() const noexcept EVENFLOW_REALTIME
    {
        return song_ != nullptr && song_->changes_signature() && taken_held_signature_ == 0;
    }
    // Plays from the position, at `rate_`.
    [[nodiscard]] TransportBlock advance(std::uint32_t frames) noexcept EVENFLOW_REALTIME;
    // Counts on for so many frames, if it does.
    [[nodiscard]] std::optional<TransportBlock::CountIn> count(std::uint32_t frames) noexcept
        EVENFLOW_REALTIME;
    // The range that will bring it back, from `first_tick` on.
    [[nodiscard]] std::optional<LoopRange> loop_from(Tick first_tick) const noexcept
        EVENFLOW_REALTIME;
    void take_time_signature() noexcept EVENFLOW_REALTIME;
    void change_time_signature(const TimeSignature& signature) noexcept EVENFLOW_REALTIME;
    // The position has moved: back before the last change of the time signature, that is
    // forgotten (TR-13).
    void place_bars() noexcept EVENFLOW_REALTIME;

    // As one number, for an atomic.
    [[nodiscard]] static constexpr std::int32_t packed(const TimeSignature& signature) noexcept
    {
        return signature.numerator * 256 + signature.denominator;
    }
    [[nodiscard]] static constexpr TimeSignature unpacked(std::int32_t signature) noexcept
    {
        return {.numerator = signature / 256, .denominator = signature % 256};
    }

    // UI to audio thread.
    SpscQueue<Command, 64> commands_;
    std::atomic<std::int32_t> requested_tempo_{Tempo{}.hundredths_of_bpm()};
    std::atomic<std::int32_t> requested_signature_{packed(TimeSignature{})};
    // Held against the song, 0 for none. A Scene writes them on the audio thread.
    std::atomic<std::int32_t> held_tempo_{0};
    std::atomic<std::int32_t> held_signature_{0};

    // Audio thread to UI.
    std::atomic<bool> published_playing_{false};
    std::atomic<bool> published_clock_lost_{false};
    std::atomic<Tick> published_tick_{0};
    std::atomic<std::int32_t> published_tempo_{Tempo{}.hundredths_of_bpm()};
    std::atomic<std::int32_t> published_signature_{packed(TimeSignature{})};
    std::atomic<Tick> published_origin_{0};
    std::atomic<int> published_count_in_{0};
    std::atomic<std::int64_t> published_bars_{0};
    std::atomic<Tick> published_goes_to_{-1}; // below 0 for nowhere
    std::atomic<Tick> published_leaves_at_{0};
    static_assert(std::atomic<Tick>::is_always_lock_free);
    static_assert(std::atomic<std::int32_t>::is_always_lock_free);

    // Audio thread only (and prepare(), while the audio thread is idle).
    TickRate rate_{48'000, Tempo{}};
    bool playing_ = false;
    // Playing has started, or the position has moved, since the last block that
    // played.
    bool starts_ = false;
    TickPosition position_;
    // The first tick whose events have not sounded yet.
    Tick next_tick_ = 0;
    // Where it was last located to or started from (TR-21).
    TickPosition home_;
    std::optional<Tick> jump_to_{};
    bool jumps_now_ = false;
    struct Going {
        Tick to = 0;
        LaunchQuantization quantization{};
    };
    std::optional<Going> going_{};
    std::optional<LoopRange> loop_{};
    const TempoMap* song_ = nullptr;
    // The tick it has played on from since it was last somewhere else.
    Tick came_from_ = 0;
    Meter meter_;
    std::int32_t taken_signature_ = packed(TimeSignature{}); // the last one requested
    std::int32_t taken_tempo_ = Tempo{}.hundredths_of_bpm();
    std::int32_t taken_held_tempo_ = 0;
    std::int32_t taken_held_signature_ = 0;
    // The tempo to show, and whether it is the clock source's.
    Tempo tempo_;
    bool follows_ = false;
    // What to tell of the block being processed.
    TransportBlock::Events events_;
    // A launch waits for the clock source to play.
    bool launch_waits_ = false;
    // Playing starts with the modular's next pulse: the user asked for it, or its run did; or
    // it starts with a shared bar.
    enum class Waits : std::uint8_t { no, for_user, for_run, for_others };
    Waits waits_ = Waits::no;
    // How many bars there would be to count in, and the count-in there is.
    int count_in_bars_ = 0;
    struct CountIn {
        int bars = 0;
        Tick length = 0; // 0 until its first block, which knows the bars
        TickPosition at{};
        Tick next_tick = 0;
    };
    std::optional<CountIn> count_in_{};
    bool stops_at_once_ = false;
    std::optional<std::uint32_t> plays_at_; // play_at()
    bool plays_for_launch_ = false;
    // Playing in time with the clock source, `apart_` ticks, a whole number of
    // clocks, ahead of where it is: not 0 only if it did not start the transport.
    bool in_time_ = false;
    Tick apart_ = 0;
    bool catching_up_ = false; // or waiting for it
    bool clock_lost_ = false;
    // The shared beat, and the tempo that the others and this one agree on, in hundredths; 0
    // while there is none.
    const SharedBeat* shared_ = nullptr;
    std::int32_t agreed_tempo_ = 0;
    std::optional<Tempo> gives_tempo_;
    std::optional<SharedStart> gives_beat_;
    std::optional<Tempo> took_tempo_;
    // Where the shared beat is when playing starts, and the position less the shared beat.
    double starts_at_ = 0.0;
    double ahead_ = 0.0;
};

} // namespace evenflow::engine
