// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The filter (FLT-1..6, FX-4): a TPT/ZDF state-variable filter with a stereo
// envelope follower and LFO of its own, a soft-saturating drive that runs at
// twice the rate when it is on, and a dry/wet mix. Its envelope follows its input,
// or its sidechain (FLT-4).

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/mixer.hpp>

#include "effect_lfo.hpp"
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
        double lfo_octaves = 0.0;
        EffectLfo::At lfo{};
        double mix = 100.0;
    };

    void initialize(Settings settings, const ModulationTime& time) noexcept EVENFLOW_REALTIME;
    SettingsAt read_settings(Settings settings, std::size_t frame) const noexcept EVENFLOW_REALTIME;
    void start_config_fade(Config wanted) noexcept EVENFLOW_REALTIME;
    void finish_config_fade() noexcept EVENFLOW_REALTIME;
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

    EffectLfo lfo_;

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
