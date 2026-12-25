// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The VCA (TOOL-37) and the Mixer (TOOL-36), which is up to eight of them: kinds of module
// (modulator.hpp).

#include <evenflow/engine/cv_tool.hpp>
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
    static constexpr double max_volts = 10.0; // of the own controls of its inputs
    static constexpr double range_db = 60.0;  // that Exponential goes through before silence

    enum Setting : std::size_t { signal, opened, cv, by, curve, count };

    double input = 0.0; // in volts
    // From 0 to 1. A new one is closed, and opens as far as what is patched to it says.
    double level = 0.0;
    double level_cv = 0.0; // in volts: what goes into the level's input
    double amount = 1.0;   // from -1 to +1: at 1, 10 V there open it all the way
    VcaResponse response = VcaResponse::linear;

    template <typename Self, typename Settings>
    static void describe(Self& vca, Settings& settings)
    {
        settings.number("input", vca.input, -max_volts, max_volts);
        settings.number("open", vca.level, 0.0, 1.0); // "level" is that of every module (MOD-20)
        settings.number("level_cv", vca.level_cv, -max_volts, max_volts);
        settings.number("amount", vca.amount, -1.0, 1.0);
        settings.word("response", vca.response, vca_response_words);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return 1; }
    [[nodiscard]] std::string output_name(std::size_t) const { return {}; }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(std::uint64_t seed) const;

    friend bool operator==(const Vca&, const Vca&) = default;
};
void check_settings(const Vca& vca);

struct Mixer {
    static constexpr std::size_t max_channels = 8;

    struct Channel {
        enum Setting : std::size_t { add = Vca::count, count };

        Vca vca{.level = 1.0};
        // What it puts out goes on into the next channel's output too, which so has the mix of
        // both. Nothing for the last one.
        bool add_to_next = true;

        template <typename Self, typename Settings>
        static void describe(Self& channel, Settings& settings)
        {
            Vca::describe(channel.vca, settings);
            settings.flag("add_to_next", channel.add_to_next, true);
        }

        friend bool operator==(const Channel&, const Channel&) = default;
    };

    std::vector<Channel> channels = std::vector<Channel>(4); // 1 to max_channels

    template <typename Self, typename Settings>
    static void describe(Self& mixer, Settings& settings)
    {
        settings.each("channels", mixer.channels, max_channels);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return channels.size(); }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(std::uint64_t seed) const;

    friend bool operator==(const Mixer&, const Mixer&) = default;
};
void check_settings(const Mixer& mixer);

} // namespace evenflow::engine
