// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Div / Mult (TOOL-16): a kind of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

enum class DivMultMode : std::uint8_t { divide, multiply };
inline constexpr std::array<SettingWord<DivMultMode>, 2> div_mult_mode_words{
    {{DivMultMode::divide, "divide"}, {DivMultMode::multiply, "multiply"}}};

// Makes slower or faster gates of those that come in.
// - Dividing, it counts them from its reset, the first being 1, and lets through that one and
//   then every so manieth after it, or a few later by its shift, each as long as it is.
// - Multiplying, it puts out so many for each that comes in, evenly over the time between that
//   one and the one before. Until there have been two since the reset it does not know that time,
//   and lets them through as they are.
struct DivMult {
    static constexpr ModuleWords words{"div_mult", "Div / Mult", "DIV", 'D'};
    static constexpr bool runs_per_voice = true;
    static constexpr int min_by = 2;
    static constexpr int max_by = 64;
    static constexpr double min_length = 0.01;
    static constexpr double max_volts = 10.0;

    enum Setting : std::size_t { gates, restarts, does, by_much, later, long_for, count };

    double gate = 0.0; // in volts, as is the reset
    double reset = 0.0;
    DivMultMode mode = DivMultMode::divide;
    int by = min_by;
    int shift = 0;       // to max_by - 1; only dividing
    double length = 0.5; // of the time from one gate to the next, to 1; only multiplying

    template <typename Self, typename Settings>
    static void describe(Self& div_mult, Settings& settings)
    {
        settings.number("gate", div_mult.gate, -max_volts, max_volts);
        settings.number("reset", div_mult.reset, -max_volts, max_volts);
        settings.word("mode", div_mult.mode, div_mult_mode_words);
        settings.whole("by", div_mult.by, min_by, max_by);
        settings.whole("shift", div_mult.shift, 0, max_by - 1);
        settings.number("length", div_mult.length, min_length, 1.0);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] static constexpr std::size_t started_by() noexcept { return restarts; }
    [[nodiscard]] std::size_t output_count() const noexcept { return 1; }
    [[nodiscard]] std::string output_name(std::size_t) const { return {}; }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return true; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return true; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const DivMult&, const DivMult&) = default;
};
void check_settings(const DivMult& div_mult);

} // namespace evenflow::engine
