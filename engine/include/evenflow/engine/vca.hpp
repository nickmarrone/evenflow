// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The VCA (TOOL-37): a kind of module (modulator.hpp).
// Each channel puts out as much of its input as its level says. The first output is Mix, the sum
// of the channels whose own output is not patched (TOOL-9).

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// How much a VCA lets through at a level.
enum class VcaResponse : std::uint8_t {
    linear,
    exponential, // evenly in decibels
    logarithmic, // Exponential the other way round
};
inline constexpr std::array<SettingWord<VcaResponse>, 3> vca_response_words{
    {{VcaResponse::linear, "linear"},
     {VcaResponse::exponential, "exponential"},
     {VcaResponse::logarithmic, "logarithmic"}}};

struct Vca {
    static constexpr ModuleWords words{"vca", "VCA", "VCA", 'V'};
    static constexpr bool runs_per_voice = true;
    static constexpr std::size_t max_channels = 8;
    static constexpr double max_volts = 10.0; // of an input's own control
    static constexpr double range_db = 60.0;  // that Exponential goes through before silence

    static constexpr std::size_t mix = 0;
    [[nodiscard]] static constexpr std::size_t output(std::size_t channel) noexcept
    {
        return channel + 1;
    }

    struct Channel {
        enum Setting : std::size_t { signal, opened, curve, count };

        double input = 0.0; // in volts
        // From 0 to 1. A new one is closed, and opens as far as what is patched to it says.
        double level = 0.0;
        VcaResponse response = VcaResponse::linear;

        template <typename Self, typename Settings>
        static void describe(Self& channel, Settings& settings)
        {
            settings.number("input", channel.input, -max_volts, max_volts);
            settings.number("level", channel.level, 0.0, 1.0);
            settings.word("response", channel.response, vca_response_words);
        }

        friend bool operator==(const Channel&, const Channel&) = default;
    };

    std::vector<Channel> channels = std::vector<Channel>(4); // 1 to max_channels

    template <typename Self, typename Settings>
    static void describe(Self& vca, Settings& settings)
    {
        settings.each("channels", vca.channels, max_channels);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return 1 + channels.size(); }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Vca&, const Vca&) = default;
};
void check_settings(const Vca& vca);

} // namespace evenflow::engine
