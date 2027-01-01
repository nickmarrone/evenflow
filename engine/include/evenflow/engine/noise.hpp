// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Noise (TOOL-60): a kind of module (modulator.hpp).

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

// How strong it is by the frequency.
enum class NoiseColour : std::uint8_t {
    white, // the same at each: another value on every frame, each as likely as the others
    pink,  // 3 dB less with each octave up
    brown, // 6 dB less
    blue,  // 3 dB more
};
inline constexpr std::array<SettingWord<NoiseColour>, 4> noise_colour_words{
    {{NoiseColour::white, "white"},
     {NoiseColour::pink, "pink"},
     {NoiseColour::brown, "brown"},
     {NoiseColour::blue, "blue"}}};

// Noise from -5 to +5 V. It is the same each time the Project is played from the start (TOOL-7).
struct Noise {
    // Z for the hiss
    static constexpr ModuleWords words{"noise", "Noise", "NOI", 'Z'};
    static constexpr bool runs_per_voice = true;
    enum Setting : std::size_t { of_colour, count };

    NoiseColour colour = NoiseColour::white;
    static constexpr int max_sequence = std::numeric_limits<int>::max();

    // Which of the sequences its id gives it it plays; reseeding picks another (RND-8).
    int sequence = 0;

    template <typename Self, typename Settings>
    static void describe(Self& noise, Settings& settings)
    {
        settings.word("noise_colour", noise.colour, noise_colour_words);
        settings.whole("sequence", noise.sequence, 0, max_sequence);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return 1; }
    [[nodiscard]] std::string output_name(std::size_t) const { return {}; }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Noise&, const Noise&) = default;
};
void check_settings(const Noise& noise);

} // namespace evenflow::engine
