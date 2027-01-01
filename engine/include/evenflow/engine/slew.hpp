// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Slew (TOOL-11): a kind of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/settings.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

// Follows its input no faster than it may. With a curve, the way to a new value is bent as a
// stage of an envelope is, and takes as long as it would without.
struct Slew {
    static constexpr ModuleWords words{"slew", "Slew", "SLW", 'S'};
    static constexpr bool runs_per_voice = true;
    static constexpr double max_volts = 10.0;
    static constexpr double max_seconds = 60.0;

    enum Setting : std::size_t {
        signal, rise, fall, sync, rise_note, fall_note, rise_bend, fall_bend, count
    };

    double input = 0.0; // in volts
    double rise_s = 0.1; // for 10 V, as is the fall
    double fall_s = 0.1;
    bool synced = false; // then these two instead
    LfoCycle rise_length{.bars = 0, .note = 4};
    LfoCycle fall_length{.bars = 0, .note = 4};
    double rise_curve = 0.0; // from -1 to +1 (MOD-4)
    double fall_curve = 0.0;

    template <typename Self, typename Settings>
    static void describe(Self& slew, Settings& settings)
    {
        settings.number("input", slew.input, -max_volts, max_volts);
        settings.number("rise_s", slew.rise_s, 0.0, max_seconds);
        settings.number("fall_s", slew.fall_s, 0.0, max_seconds);
        settings.flag("synced", slew.synced, false);
        settings.word("rise_length", slew.rise_length, lfo_cycle_words);
        settings.word("fall_length", slew.fall_length, lfo_cycle_words);
        settings.number("rise_curve", slew.rise_curve, -1.0, 1.0);
        settings.number("fall_curve", slew.fall_curve, -1.0, 1.0);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return 1; }
    [[nodiscard]] std::string output_name(std::size_t) const { return {}; }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Slew&, const Slew&) = default;
};
void check_settings(const Slew& slew);

} // namespace evenflow::engine
