// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// The metronome (TR-7): while the transport runs, a short click on every beat
// of the Project's time signature, higher and louder on the downbeat. The
// click is synthesized, so it needs no files. Clicks are placed on the sample
// where the beat's tick sounds (TR-6), whatever the block size, and bars are
// counted from tick 0 (TR-12).
//
// The UI thread changes the settings through lock-free atomics, which the
// audio thread reads at the start of each block, so a change is heard within
// one block. It is off by default.
class Metronome {
public:
    // output() value for "mixed into Main", wherever Main goes (TRK-13).
    static constexpr std::int32_t main_output = -1;
    // And for the cue output (CUE-3); into Main while there is none.
    static constexpr std::int32_t cue_output = -2;

    // Click levels at full volume: the downbeat's, and the other beats'.
    static constexpr double accent_level = 1.0;
    static constexpr double beat_level = 0.7;
    static constexpr double default_volume = 0.5;

    // The click: a decaying sine burst, this long, at these pitches.
    static constexpr double click_seconds = 0.02;
    static constexpr double accent_hz = 1'500.0;
    static constexpr double beat_hz = 1'000.0;

    Metronome() = default;
    Metronome(const Metronome&) = delete;
    Metronome& operator=(const Metronome&) = delete;
    Metronome(Metronome&&) = delete;
    Metronome& operator=(Metronome&&) = delete;
    ~Metronome() = default;

    // ---- Any thread -----------------------------------------------------------

    void set_enabled(bool enabled) noexcept { enabled_.store(enabled, std::memory_order_relaxed); }
    [[nodiscard]] bool enabled() const noexcept { return enabled_.load(std::memory_order_relaxed); }

    // The metronome's own level, linear from 0 (silent) to 1; clamped. NaN is
    // ignored.
    void set_volume(double volume) noexcept;
    [[nodiscard]] double volume() const noexcept { return volume_.load(std::memory_order_relaxed); }

    // Where the click goes: main_output, cue_output, or a single output channel
    // counted from 0 (a channel the device lacks is silent). Anything else means
    // main_output.
    void set_output(std::int32_t channel) noexcept;
    [[nodiscard]] std::int32_t output() const noexcept
    {
        return output_.load(std::memory_order_relaxed);
    }

    // ---- Off the audio thread, while no block is being processed -------------

    // Sets the sample rate (> 0) and ends any click sounding.
    void prepare(std::uint32_t sample_rate) noexcept;

    // ---- Audio thread --------------------------------------------------------

    // Writes frames [begin, begin + count) of the block to `out[0 .. count)`: the
    // clicks of beats in the block that sound there, and the tails of earlier
    // ones, at the current volume. Beats start clicks only while the block plays
    // and the metronome is on, and in a count-in (REC-19). Never allocates, locks or waits (RT-1).
    void render(const TransportBlock& block, std::size_t begin, std::size_t count,
                double* out) noexcept EVENFLOW_REALTIME;

private:
    // The click sounding, if any.
    struct Voice {
        std::size_t left = 0; // samples still to play; 0: none
        double level = 0.0;
        double phase = 0.0;
        double phase_step = 0.0;
        double envelope = 0.0;
    };

    void start(bool accent) noexcept EVENFLOW_REALTIME;
    void play(Voice& voice, double* out, std::size_t count, double volume) noexcept
        EVENFLOW_REALTIME;

    std::atomic<bool> enabled_{false};
    std::atomic<double> volume_{default_volume};
    std::atomic<std::int32_t> output_{main_output};
    static_assert(std::atomic<bool>::is_always_lock_free);
    static_assert(std::atomic<double>::is_always_lock_free);
    static_assert(std::atomic<std::int32_t>::is_always_lock_free);

    // Audio thread only (and prepare(), while the audio thread is idle).
    std::uint32_t sample_rate_ = 48'000;
    std::size_t click_frames_ = 960;
    double decay_ = 0.0; // the envelope's factor from one sample to the next
    Voice voice_;
};

} // namespace evenflow::engine
