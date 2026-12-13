// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>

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
    constexpr TransportBlock(bool playing, bool starts, TickPosition start, TickRate rate,
                             std::uint32_t frames, Tick first_tick, Tick end_tick) noexcept
        : playing_(playing), starts_(starts), start_(start), rate_(rate), frames_(frames),
          first_tick_(first_tick), end_tick_(end_tick)
    {
    }

    [[nodiscard]] constexpr bool playing() const noexcept { return playing_; }
    // Whether playing starts with this block's first sample: from a stop, or from
    // another song position than the one the last block led to (CV-32).
    [[nodiscard]] constexpr bool starts() const noexcept { return starts_; }
    // The position of the block's first sample.
    [[nodiscard]] constexpr TickPosition start() const noexcept { return start_; }
    // The sample rate and tempo for the whole block.
    [[nodiscard]] constexpr TickRate rate() const noexcept { return rate_; }
    [[nodiscard]] constexpr std::uint32_t frames() const noexcept { return frames_; }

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

private:
    bool playing_;
    bool starts_;
    TickPosition start_;
    TickRate rate_;
    std::uint32_t frames_;
    Tick first_tick_;
    Tick end_tick_;
};

// The transport as last reported by the audio thread, for display. The
// fields are read separately, so they may come from consecutive blocks.
struct TransportState {
    bool playing = false;
    Tick tick = 0; // the whole tick of the next block's first sample
    Tempo tempo;
};

// The one transport that drives the Project (TR-1): play, stop, the musical
// position and the tempo.
//
// The UI thread (one thread at a time: there is a single producer) sends
// play and stop as commands through a lock-free queue, and the tempo through
// an atomic; the audio thread applies them at the start of its next block,
// so they take effect at once (TR-4) without locks (RT-1). The audio thread
// reports back through atomics, read with state().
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
    // Halts playback where it is; while already stopped, returns the position
    // to tick 0 (TR-2). Each call is one command: two calls before the next
    // block still stop and then return to the start. Returns false if too
    // many commands are waiting (nothing is sent).
    bool stop() noexcept;
    // Sets the tempo (TR-4). Only the latest value set before a block counts.
    void set_tempo(Tempo tempo) noexcept;

    // Any thread.
    [[nodiscard]] TransportState state() const noexcept;

    // ---- Off the audio thread, while no block is being processed -----------

    // Sets the sample rate (> 0) for the blocks that follow. The musical
    // position is kept, its fraction rescaled to the new rate.
    void prepare(std::uint32_t sample_rate) noexcept;

    // ---- Audio thread --------------------------------------------------------

    // Applies the commands and tempo sent since the last block, then plays (or
    // not) `frames` samples, advancing the position. A clock source's tempo,
    // `followed`, counts in place of the one set, which stays for when there is
    // none (SYNC-10). Returns what happened over the block. Never allocates,
    // locks or waits (RT-1).
    [[nodiscard]] TransportBlock process(std::uint32_t frames,
                                         std::optional<Tempo> followed = std::nullopt) noexcept
        EVENFLOW_REALTIME;

private:
    enum class Command : std::uint8_t { play, stop };

    void apply(Command command) noexcept;
    void publish() noexcept;

    // UI to audio thread.
    SpscQueue<Command, 64> commands_;
    std::atomic<std::int32_t> requested_tempo_{Tempo{}.hundredths_of_bpm()};

    // Audio thread to UI.
    std::atomic<bool> published_playing_{false};
    std::atomic<Tick> published_tick_{0};
    std::atomic<std::int32_t> published_tempo_{Tempo{}.hundredths_of_bpm()};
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
};

} // namespace evenflow::engine
