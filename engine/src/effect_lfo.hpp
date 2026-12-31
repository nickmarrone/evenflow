// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The LFO inside an effect (FLT-5, FX-10): the waveforms and rates of the LFO Modulator, free
// or synced, read once for each side. A change of waveform, sync or cycle goes over in a fade,
// as does a jump of the transport while it runs.

#include <evenflow/engine/destination_block.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

class EffectLfo {
public:
    struct Config {
        std::size_t waveform = 0; // of lfo_waveform_words
        bool synced = true;
        std::size_t cycle = 18; // of lfo_cycle_words
        friend bool operator==(const Config&, const Config&) noexcept = default;
    };
    // Its settings in one frame.
    struct At {
        Config config{};
        double rate = 1.0;  // in Hz, when it is free
        double phase = 0.0; // in degrees: how far the right side is ahead
    };

    // The random waveforms go by `seed`.
    EffectLfo(std::uint64_t seed, std::size_t fade_frames) noexcept
        : seed_(seed), fade_frames_(fade_frames)
    {
    }

    // Audio thread. Its first block, which it begins too.
    void start(const Config& config, const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    void begin_block(const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    // Left and right at frame `n` of the block, one after another. Nothing is worked out for
    // one that is not `heard`, but it goes on.
    [[nodiscard]] std::array<double, 2> next(const At& at, const ModulationTime& time,
                                             std::size_t n, bool heard) noexcept EVENFLOW_REALTIME;
    // Goes on over a block in which nothing sounds, and which it begins too.
    void skip(const Config& config, const DestinationBlock& rate, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME;
    void reset() noexcept EVENFLOW_REALTIME;

private:
    struct Voice {
        Config config{};
        double phase = 0.0;
        std::int64_t cycle = 0;
    };

    void stay(const Config& config) noexcept EVENFLOW_REALTIME;
    // It has put out nothing yet, or only where nothing sounded.
    void forget_output() noexcept EVENFLOW_REALTIME;
    // It goes over from what it last put out to where it is now (FX-2).
    void leave() noexcept EVENFLOW_REALTIME;
    void change(const Config& wanted, const ModulationTime& time,
                std::size_t frame) noexcept EVENFLOW_REALTIME;
    static void follow(Voice& voice, const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    static void follow_at(Voice& voice, const ModulationTime& time,
                          std::size_t frame) noexcept EVENFLOW_REALTIME;
    static void advance(Voice& voice, double rate_hz,
                        const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static Tick cycle_ticks(const Config& config, Tick ticks_per_bar) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] static bool counts_bars(const Config& config) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double value(const Voice& voice, double phase_offset) const noexcept
        EVENFLOW_REALTIME;

    std::uint64_t seed_;
    std::size_t fade_frames_;
    Voice current_{};
    Voice old_{};
    bool fading_ = false;
    GainRamp fade_{};
    std::array<double, 2> last_{};
    // Whether it put out the frame before this one, and where it was when the transport
    // moved, of which `leaving_` is still there.
    bool ran_ = false;
    std::array<double, 2> left_at_{};
    GainRamp leaving_{};
};

} // namespace evenflow::engine
