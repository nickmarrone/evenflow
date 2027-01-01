// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Hold (TOOL-19, TOOL-20): a kind of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

enum class HoldMode : std::uint8_t {
    sample, // takes what is at the input as the gate goes on
    track,  // follows the input while the gate is on
};
inline constexpr std::array<SettingWord<HoldMode>, 2> hold_mode_words{
    {{HoldMode::sample, "sample"}, {HoldMode::track, "track"}}};

struct Hold {
    static constexpr ModuleWords words{"hold", "Hold", "HLD", 'H'};
    static constexpr bool runs_per_voice = true;
    static constexpr double max_volts = 10.0;
    static constexpr double max_glide = 10.0;
    static constexpr int max_sequence = std::numeric_limits<int>::max();

    enum Setting : std::size_t { signal, gates, how, glides, count };

    // In volts, as is the gate. With nothing patched there, Sample takes a random value instead,
    // the same ones each time the Project is played from the start (TOOL-7).
    double input = 0.0;
    double gate = 0.0;
    HoldMode mode = HoldMode::sample;
    double glide_s = 0.0; // to a new value, or to the input as it follows that again
    // Which of the sequences its id gives it those are of; reseeding picks another (RND-8).
    int sequence = 0;

    template <typename Self, typename Settings>
    static void describe(Self& hold, Settings& settings)
    {
        settings.number("input", hold.input, -max_volts, max_volts);
        settings.number("gate", hold.gate, -max_volts, max_volts);
        settings.word("mode", hold.mode, hold_mode_words);
        settings.number("glide_s", hold.glide_s, 0.0, max_glide);
        settings.whole("sequence", hold.sequence, 0, max_sequence);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return 1; }
    [[nodiscard]] std::string output_name(std::size_t) const { return {}; }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Hold&, const Hold&) = default;
};
void check_settings(const Hold& hold);

} // namespace evenflow::engine
