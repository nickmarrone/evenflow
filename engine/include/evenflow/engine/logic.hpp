// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Logic (TOOL-13, TOOL-14) and Compare (TOOL-15), which make gates of gates and of voltages:
// kinds of module (modulator.hpp).

#include <evenflow/engine/cv_tool.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

struct Logic {
    static constexpr std::size_t min_inputs = 2;
    static constexpr std::size_t max_inputs = 4;
    static constexpr double max_volts = 10.0;

    enum Output : std::size_t { all, any, odd, not_all, none, even, higher, lower, outputs };

    struct Input {
        double volts = 0.0; // of its own control: 10 V are a gate that is on

        template <typename Self, typename Settings>
        static void describe(Self& input, Settings& settings)
        {
            settings.number("input", input.volts, -max_volts, max_volts);
        }

        friend bool operator==(const Input&, const Input&) = default;
    };

    std::vector<Input> inputs = std::vector<Input>(min_inputs); // to max_inputs

    template <typename Self, typename Settings>
    static void describe(Self& logic, Settings& settings)
    {
        settings.each("inputs", logic.inputs, max_inputs);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs; }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t output) noexcept
    {
        return output != higher && output != lower;
    }
    [[nodiscard]] std::unique_ptr<CvModule> module(std::uint64_t seed) const;

    friend bool operator==(const Logic&, const Logic&) = default;
};
void check_settings(const Logic& logic);

struct Compare {
    static constexpr double max_volts = 10.0;
    static constexpr double max_margin = 5.0;

    enum Setting : std::size_t { one, other, gap, count };
    enum Output : std::size_t { above, opposite, outputs };

    double first = 0.0;  // in volts
    double second = 0.0; // in volts
    // The gate goes on as the first rises above the second, and off once it is this far below.
    double margin = 0.0; // in volts

    template <typename Self, typename Settings>
    static void describe(Self& compare, Settings& settings)
    {
        settings.number("first", compare.first, -max_volts, max_volts);
        settings.number("second", compare.second, -max_volts, max_volts);
        settings.number("margin", compare.margin, 0.0, max_margin);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs; }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return true; }
    [[nodiscard]] std::unique_ptr<CvModule> module(std::uint64_t seed) const;

    friend bool operator==(const Compare&, const Compare&) = default;
};
void check_settings(const Compare& compare);

} // namespace evenflow::engine
