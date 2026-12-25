// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Chance (TOOL-17, TOOL-18): a kind of module (modulator.hpp).

#include <evenflow/engine/cv_tool.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// Lets each gate out by one of its outputs, which is drawn as the gate goes on. The draws are
// the same each time the Project is played from the start (TOOL-7).
struct Chance {
    static constexpr std::size_t min_outputs = 2;
    static constexpr std::size_t max_outputs = 8;
    static constexpr double max_volts = 10.0;
    static constexpr int max_sequence = std::numeric_limits<int>::max();

    enum Setting : std::size_t { gates, balanced, changes, stays, weights };

    struct Output {
        // From 0 to 1: how often it is drawn, against the others. With all at 0 none is.
        double weight = 1.0;

        template <typename Self, typename Settings>
        static void describe(Self& output, Settings& settings)
        {
            settings.number("weight", output.weight, 0.0, 1.0);
        }

        friend bool operator==(const Output&, const Output&) = default;
    };

    double gate = 0.0; // in volts
    // With two outputs, in place of their weights: how often it is the second, from 0 to 1.
    double balance = 0.5;
    // What is drawn is how far to go on from the last output: not at all for the first weight,
    // to the next one for the second, and so on.
    bool change_sides = false;
    // The output drawn is on until another is, instead of as long as the gate.
    bool stay_on = false;
    std::vector<Output> outputs = std::vector<Output>(min_outputs); // to max_outputs
    // Which of the sequences its id gives it it draws by; reseeding picks another (RND-8).
    int sequence = 0;

    template <typename Self, typename Settings>
    static void describe(Self& chance, Settings& settings)
    {
        settings.number("gate", chance.gate, -max_volts, max_volts);
        settings.number("balance", chance.balance, 0.0, 1.0);
        settings.flag("change_sides", chance.change_sides, false);
        settings.flag("stay_on", chance.stay_on, false);
        settings.each("weights", chance.outputs, max_outputs);
        settings.whole("sequence", chance.sequence, 0, max_sequence);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs.size(); }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return true; }
    [[nodiscard]] std::unique_ptr<CvModule> module(std::uint64_t seed) const;

    friend bool operator==(const Chance&, const Chance&) = default;
};
void check_settings(const Chance& chance);

} // namespace evenflow::engine
