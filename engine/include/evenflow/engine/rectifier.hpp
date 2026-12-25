// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Rectifier (TOOL-10): a kind of module (modulator.hpp).

#include <evenflow/engine/cv_tool.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

struct Rectifier {
    static constexpr double max_volts = 10.0;

    enum Setting : std::size_t { signal, line, count };
    enum Output : std::size_t { positive, negative, full, outputs };

    double input = 0.0; // in volts
    // What counts as 0: the outputs are how far the input is above it, below it, and away
    // from it.
    double zero = 0.0; // in volts

    template <typename Self, typename Settings>
    static void describe(Self& rectifier, Settings& settings)
    {
        settings.number("input", rectifier.input, -max_volts, max_volts);
        settings.number("zero", rectifier.zero, -max_volts, max_volts);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return outputs; }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return true; }
    [[nodiscard]] std::unique_ptr<CvModule> module(std::uint64_t seed) const;

    friend bool operator==(const Rectifier&, const Rectifier&) = default;
};
void check_settings(const Rectifier& rectifier);

} // namespace evenflow::engine
