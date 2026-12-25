// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Divider (TOOL-16): a kind of module (modulator.hpp).

#include <evenflow/engine/cv_tool.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// Lets every so manieth gate through. It counts them from its reset, the first being 1, and
// each output lets through that one and then every so manieth after it, or a few later by its
// shift. A gate goes through as long as it is.
struct Divider {
    static constexpr std::size_t max_outputs = 8;
    static constexpr int min_every = 2;
    static constexpr int max_every = 64;
    static constexpr double max_volts = 10.0;

    enum Setting : std::size_t { gates, restarts, outputs };

    struct Output {
        enum Setting : std::size_t { nth, later, count };

        int every = min_every;
        int shift = 0; // to max_every - 1

        template <typename Self, typename Settings>
        static void describe(Self& output, Settings& settings)
        {
            settings.whole("every", output.every, min_every, max_every);
            settings.whole("shift", output.shift, 0, max_every - 1);
        }

        friend bool operator==(const Output&, const Output&) = default;
    };

    double gate = 0.0;  // in volts, as is the reset
    double reset = 0.0;
    std::vector<Output> divisions{Output{}}; // 1 to max_outputs

    template <typename Self, typename Settings>
    static void describe(Self& divider, Settings& settings)
    {
        settings.number("gate", divider.gate, -max_volts, max_volts);
        settings.number("reset", divider.reset, -max_volts, max_volts);
        settings.each("divisions", divider.divisions, max_outputs);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] static constexpr std::size_t started_by() noexcept { return restarts; }
    [[nodiscard]] std::size_t output_count() const noexcept { return divisions.size(); }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return true; }
    [[nodiscard]] std::unique_ptr<CvModule> module(std::uint64_t seed) const;

    friend bool operator==(const Divider&, const Divider&) = default;
};
void check_settings(const Divider& divider);

} // namespace evenflow::engine
