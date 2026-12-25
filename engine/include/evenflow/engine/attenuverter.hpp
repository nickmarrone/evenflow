// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Attenuverter (TOOL-8, TOOL-9): a kind of module (modulator.hpp). Its settings, as the
// document holds them.
// Each channel puts out its input times its level, and its offset on top. The first output is
// Mix, the sum of them all, so that each output keeps its place when channels are added.

#include <evenflow/engine/cv_tool.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

struct Attenuverter {
    static constexpr std::size_t max_channels = 8;
    static constexpr double max_volts = 10.0; // of an input's own control and of an offset

    static constexpr std::size_t mix = 0;
    [[nodiscard]] static constexpr std::size_t output(std::size_t channel) noexcept
    {
        return channel + 1;
    }

    struct Channel {
        double input = 0.0;  // in volts: the steady voltage under what is patched in (TOOL-2)
        double level = 1.0;  // from -1 to +1
        double offset = 0.0; // in volts

        template <typename Self, typename Settings>
        static void describe(Self& channel, Settings& settings)
        {
            settings.number("input", channel.input, -max_volts, max_volts);
            settings.number("level", channel.level, -1.0, 1.0);
            settings.number("offset", channel.offset, -max_volts, max_volts);
        }

        friend bool operator==(const Channel&, const Channel&) = default;
    };

    std::vector<Channel> channels{Channel{}}; // 1 to max_channels

    template <typename Self, typename Settings>
    static void describe(Self& attenuverter, Settings& settings)
    {
        settings.each("channels", attenuverter.channels, max_channels);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return 1 + channels.size(); }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(std::uint64_t seed) const;

    friend bool operator==(const Attenuverter&, const Attenuverter&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Attenuverter& attenuverter);

} // namespace evenflow::engine
