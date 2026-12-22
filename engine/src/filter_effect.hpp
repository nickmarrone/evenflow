// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The filter (FLT-1..6, FX-4): a TPT/ZDF state-variable filter with a stereo
// envelope follower and LFO of its own, a soft-saturating drive that runs at
// twice the rate when it is on, and a dry/wet mix. Its envelope follows its input,
// or its sidechain (FLT-4).

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/mixer.hpp>

#include "sidechain_key.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

class FilterEffect final : public BuiltInEffect {
public:
    explicit FilterEffect(double sample_rate, std::uint64_t seed = 0);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override;
    void reset() noexcept EVENFLOW_REALTIME override;
    void hear_sidechain(double* left, double* right,
                        bool from_source) noexcept EVENFLOW_REALTIME override
    {
        key_.listen_to(left, right, from_source);
    }

    // For measurements: what the filter last worked with.
    [[nodiscard]] double cutoff_hz(std::size_t side) const noexcept
    {
        return last_cutoff_[side < 2 ? side : 0];
    }
    [[nodiscard]] double envelope_level() const noexcept EVENFLOW_REALTIME
    {
        return envelope_;
    }
    [[nodiscard]] double lfo_value(std::size_t side) const noexcept
    {
        return last_lfo_[side < 2 ? side : 0];
    }

private:
    enum class Type : std::uint8_t { low_pass, high_pass, band_pass, notch };

    struct Config {
        Type type = Type::low_pass;
        bool twenty_four = true;
        friend bool operator==(const Config&, const Config&) noexcept = default;
    };

    struct SvfState {
        double ic1 = 0.0;
        double ic2 = 0.0;
    };

    struct CoreState {
        SvfState section[2];
    };

    struct SvfOut {
        double low = 0.0;
        double band = 0.0;
        double high = 0.0;
    };

    struct CoreCoeffs {
        Type type = Type::low_pass;
        bool twenty_four = true;
        double g = 0.0;
        double k1 = 1.0;
        double k2 = 1.0;
        // How firmly the section that resonates is held (FLT-2); 0 for none.
        double hold = 0.0;
    };

    struct HalfbandState {
        std::array<double, 6> up_a0{};
        std::array<double, 5> up_a1{};
        std::array<double, 6> down_a0{};
        std::array<double, 5> down_a1{};
        double down_a1_previous = 0.0;
    };

    struct LfoConfig {
        std::size_t waveform = 0;
        bool synced = true;
        std::size_t cycle = 18;
        friend bool operator==(const LfoConfig&, const LfoConfig&) noexcept = default;
    };

    struct LfoVoice {
        LfoConfig config{};
        double phase = 0.0;
        std::int64_t cycle = 0;
    };

    // One base sample's settings, read once.
    struct SettingsAt {
        Type type = Type::low_pass;
        bool twenty_four = true;
        double frequency = 20000.0;
        double resonance = 0.0;
        double drive_db = 0.0;
        double envelope = 0.0;
        double attack_ms = 5.0;
        double release_ms = 150.0;
        double lfo = 0.0;
        std::size_t lfo_waveform = 0;
        bool lfo_synced = true;
        std::size_t lfo_cycle = 18;
        double lfo_rate = 1.0;
        double lfo_phase = 0.0;
        double mix = 100.0;
    };

    void initialize(Settings settings, const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    SettingsAt read_settings(Settings settings, std::size_t frame) const noexcept EVENFLOW_REALTIME;
    void begin_block_lfo(const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    void start_config_fade(Config wanted) noexcept EVENFLOW_REALTIME;
    void finish_config_fade() noexcept EVENFLOW_REALTIME;
    // The LFO goes over from what it last put out to where it is now (FX-2).
    void leave_lfo() noexcept EVENFLOW_REALTIME;
    // It has put out nothing yet, or only where nothing sounded.
    void forget_lfo_output() noexcept EVENFLOW_REALTIME;
    void start_lfo_change(const LfoConfig& wanted, const ModulationTime& time,
                          std::size_t frame) noexcept EVENFLOW_REALTIME;
    void follow_voice_time(LfoVoice& voice, const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    void follow_voice_at(LfoVoice& voice, const ModulationTime& time,
                         std::size_t frame) noexcept EVENFLOW_REALTIME;
    void advance_voice(LfoVoice& voice, double rate_hz,
                       const ModulationTime& time) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] static Tick cycle_ticks(const LfoConfig& config, Tick ticks_per_bar) noexcept
        EVENFLOW_REALTIME
    {
        const auto index = config.cycle < lfo_cycle_words.size() ? config.cycle : 0;
        return lfo_cycle_words[index].value.ticks(ticks_per_bar);
    }
    [[nodiscard]] static bool counts_bars(const LfoConfig& config) noexcept EVENFLOW_REALTIME
    {
        const auto index = config.cycle < lfo_cycle_words.size() ? config.cycle : 0;
        return lfo_cycle_words[index].value.bars > 0;
    }
    [[nodiscard]] double voice_value(const LfoVoice& voice, double phase_offset) const noexcept
        EVENFLOW_REALTIME;
    void step_lfo(const SettingsAt& at, const ModulationTime& time, double& left_out,
                  double& right_out, bool compute_output, std::size_t frame) noexcept
        EVENFLOW_REALTIME;
    void reset_cores() noexcept EVENFLOW_REALTIME;
    void reset_halfbands() noexcept EVENFLOW_REALTIME;

    // `alive`, from 0 to 1, is how far it may sound by itself.
    [[nodiscard]] static CoreCoeffs coefficients(const Config& config, double resonance,
                                                 double alive) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static double process_core(double x, const CoreCoeffs& coeffs,
                                             CoreState& state) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static double allpass_chain(double x, double* states,
                                              std::size_t count, const double* coefficients) noexcept
        EVENFLOW_REALTIME;

    double sample_rate_ = 48000.0;
    std::uint64_t seed_ = 0;
    std::size_t fade_frames_ = 1;
    bool initialized_ = false;

    Config core_config_[2]{};
    std::size_t core_from_ = 0;
    std::size_t core_to_ = 0;
    bool config_fading_ = false;
    GainRamp config_ramp_{};

    bool drive_target_ = false;
    GainRamp drive_ramp_{};

    double envelope_ = 0.0;
    // The peak of its input, falling slowly: without any it does not go on sounding.
    double heard_ = 0.0;

    Lfo lfo_template_{};
    LfoVoice lfo_current_{};
    LfoVoice lfo_old_{};
    bool lfo_fading_ = false;
    GainRamp lfo_fade_ramp_{};
    double last_lfo_[2]{};
    // Whether it put out the frame before this one, and where it was when the
    // transport moved, of which `lfo_leaving_` is still there.
    bool lfo_ran_ = false;
    double lfo_left_at_[2]{};
    GainRamp lfo_leaving_{};

    double last_cutoff_[2]{};
    double last_positive_drive_gain_ = 1.0;

    // [channel][core slot]
    CoreState path1_[2][2]{};
    CoreState path2_[2][2]{};
    HalfbandState halfband_[2]{};
    // What its envelope follows (FLT-4): its input, or its sidechain.
    SidechainKey key_;
};

} // namespace evenflow::engine
