// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Attenuverter (TOOL-8, TOOL-9): a kind of module (modulator.hpp). Its settings, as the
// document holds them; it runs as a CvAttenuverter.

#include <evenflow/engine/settings.hpp>

#include <cstddef>
#include <vector>

namespace evenflow::engine {

struct Attenuverter {
    static constexpr std::size_t max_channels = 8;
    static constexpr double max_volts = 10.0; // of an input's own control and of an offset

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

    friend bool operator==(const Attenuverter&, const Attenuverter&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Attenuverter& attenuverter);

} // namespace evenflow::engine
