// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Attenuverter (TOOL-8, TOOL-9): a kind of module (modulator.hpp). Its settings, as the
// document holds them.
// Each channel puts out its input times its level. The first output is Mix: the offset, and the
// sum of the channels whose own output is not patched.

#include <evenflow/engine/module_kind.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

struct Attenuverter {
    static constexpr ModuleWords words{"attenuverter", "Attenuverter", "ATT", 'A'};
    static constexpr bool runs_per_voice = true;
    static constexpr std::size_t max_channels = 8;
    static constexpr double max_volts = 10.0; // of an input's own control and of the offset

    static constexpr std::size_t mix = 0;
    [[nodiscard]] static constexpr std::size_t output(std::size_t channel) noexcept
    {
        return channel + 1;
    }

    enum Setting : std::size_t { up, channel }; // those of the first channel begin there

    struct Channel {
        enum Setting : std::size_t { signal, by, turns, count };

        double input = 0.0; // in volts: the steady voltage under what is patched in (TOOL-2)
        double level = 1.0; // from 0 to 1, or from -1 if it can turn over
        bool turns_over = false;

        template <typename Self, typename Settings>
        static void describe(Self& channel, Settings& settings)
        {
            settings.number("input", channel.input, -max_volts, max_volts);
            settings.number("level", channel.level, -1.0, 1.0);
            settings.flag("turns_over", channel.turns_over, false);
        }

        friend bool operator==(const Channel&, const Channel&) = default;
    };

    double offset = 0.0; // of Mix, in volts
    std::vector<Channel> channels = std::vector<Channel>(4); // 1 to max_channels

    template <typename Self, typename Settings>
    static void describe(Self& attenuverter, Settings& settings)
    {
        settings.number("offset", attenuverter.offset, -max_volts, max_volts);
        settings.each("channels", attenuverter.channels, max_channels);
    }

    // The range of a level goes by whether its channel turns over.
    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return 1 + channels.size(); }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Attenuverter&, const Attenuverter&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Attenuverter& attenuverter);

// As for every kind of CV module. A level below 0 goes to 0 where its channel does not turn over.
void set_modulator_setting(Attenuverter& attenuverter, std::size_t setting,
                           double value) noexcept;

} // namespace evenflow::engine
