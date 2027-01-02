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
#include <span>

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

    // Its five settings in frame `n`, the first of which is at `first`: the waveform, whether
    // it is synced, the cycle, the rate and the phase of the right side.
    [[nodiscard]] static At read(std::span<const DestinationBlock> settings, std::size_t first,
                                 std::size_t n) noexcept EVENFLOW_REALTIME;
    // Whether they are the same in every frame of the block.
    [[nodiscard]] static bool steady(std::span<const DestinationBlock> settings,
                                     std::size_t first) noexcept EVENFLOW_REALTIME;

    // The most places in its cycle that it is read at.
    static constexpr std::size_t most_places = 8;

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
    // The same at any places in its cycle, each `offsets` of a cycle ahead of where it is, from
    // 0 to 2; there are as many `out`, and never more than most_places. Not to be mixed with
    // the one above. The phase in `at` does not count.
    void next(const At& at, const ModulationTime& time, std::size_t n, bool heard,
              std::span<const double> offsets, std::span<double> out) noexcept EVENFLOW_REALTIME;
    // Goes on over a block in which nothing sounds, and which it begins too.
    void skip(const Config& config, const DestinationBlock& rate, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME;
    void reset() noexcept EVENFLOW_REALTIME;

private:
    struct Voice {
        Config config{};
        double phase = 0.0;
        std::int64_t cycle = 0;
        double step = 0.0; // in a frame, of one that is synced
    };
    static void pace(Voice& voice, const ModulationTime& time) noexcept EVENFLOW_REALTIME;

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
    // At each of `offsets`, and as many `out`.
    void values(const Voice& voice, std::span<const double> offsets,
                std::span<double> out) const noexcept EVENFLOW_REALTIME;

    std::uint64_t seed_;
    std::size_t fade_frames_;
    Voice current_{};
    Voice old_{};
    bool fading_ = false;
    GainRamp fade_{};
    std::array<double, most_places> last_{};
    // Whether it put out the frame before this one, and where it was when the transport
    // moved, of which `leaving_` is still there.
    bool ran_ = false;
    std::array<double, most_places> left_at_{};
    GainRamp leaving_{};
};

} // namespace evenflow::engine
