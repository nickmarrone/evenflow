// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Bernoulli Gate (TOOL-17, TOOL-18): a kind of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

// Lets each gate out by one of its two outputs, which is drawn as the gate goes on. The draws are
// the same each time the Project is played from the start (TOOL-7).
struct BernoulliGate {
    static constexpr ModuleWords words{"bernoulli_gate", "Bernoulli Gate", "BRN", 'B'};
    static constexpr bool runs_per_voice = true;
    static constexpr double max_volts = 10.0;
    static constexpr int max_sequence = std::numeric_limits<int>::max();

    enum Setting : std::size_t { gates, balanced, changes, stays, count };
    enum Output : std::size_t { heads, tails, outputs };

    double gate = 0.0;    // in volts
    double balance = 0.5; // how often it is Tails, from 0 to 1
    // What is drawn is whether to go on to the other output than last time, by Balance.
    bool change_sides = false;
    // The output drawn is on until the other is, instead of as long as the gate.
    bool stay_on = false;
    // Which of the sequences its id gives it it draws by; reseeding picks another (RND-8).
    int sequence = 0;

    template <typename Self, typename Settings>
    static void describe(Self& bernoulli, Settings& settings)
    {
        settings.number("gate", bernoulli.gate, -max_volts, max_volts);
        settings.number("balance", bernoulli.balance, 0.0, 1.0);
        settings.flag("change_sides", bernoulli.change_sides, false);
        settings.flag("stay_on", bernoulli.stay_on, false);
        settings.whole("sequence", bernoulli.sequence, 0, max_sequence);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs; }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return true; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return true; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const BernoulliGate&, const BernoulliGate&) = default;
};
void check_settings(const BernoulliGate& bernoulli);

} // namespace evenflow::engine
