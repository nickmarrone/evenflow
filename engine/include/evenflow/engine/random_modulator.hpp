// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The random Modulator (RND-1 to RND-8): a kind of Modulator (modulator.hpp),
// bipolar, whose motion never repeats. Its settings, as the document holds them; it
// runs as a RandomPlayer.

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstdint>
#include <limits>

namespace evenflow::engine {

// RND-1: how it moves.
enum class RandomCharacter : std::uint8_t {
    drift,      // on a curve from one random value to the next
    wander,     // the same, each value near the one before
    turbulence, // drift, with smaller and faster motion on top
    hold,       // a value at each step, held until the next
};
inline constexpr std::array<SettingWord<RandomCharacter>, 4> random_character_words{
    {{RandomCharacter::drift, "drift"},
     {RandomCharacter::wander, "wander"},
     {RandomCharacter::turbulence, "turbulence"},
     {RandomCharacter::hold, "hold"}}};

struct RandomModulator {
    // RND-2: steps a second, when it runs freely.
    static constexpr double min_rate_hz = 0.01;
    static constexpr double max_rate_hz = 20.0;
    static constexpr double default_rate_hz = 1.0;
    // RND-4.
    static constexpr double min_step_size = 0.01;
    static constexpr double default_step_size = 0.25;
    static constexpr int max_sequence = std::numeric_limits<int>::max();

    RandomCharacter character = RandomCharacter::drift;
    // RND-2: the length of a step, in step with the transport, or a rate of its own.
    // Each is kept while the other is used.
    bool synced = true;
    LfoCycle length{.bars = 0, .note = 2};
    double rate_hz = default_rate_hz;
    // RND-3, from 0 to 1, for Hold: the part of each step spent going from the value
    // before.
    double glide = 0.0;
    // RND-4, for Wander: the furthest a value is from the one before, as a part of
    // the whole range.
    double step_size = default_step_size;
    // RND-8: which of the sequences its id gives it plays; reseeding picks another.
    int sequence = 0;

    template <typename Self, typename Settings>
    static void describe(Self& random, Settings& settings)
    {
        settings.word("character", random.character, random_character_words);
        settings.flag("synced", random.synced, true);
        settings.word("length", random.length, lfo_cycle_words);
        settings.number("rate_hz", random.rate_hz, min_rate_hz, max_rate_hz);
        settings.number("glide", random.glide, 0.0, 1.0);
        settings.number("step_size", random.step_size, min_step_size, 1.0);
        settings.whole("sequence", random.sequence, 0, max_sequence);
    }

    friend bool operator==(const RandomModulator&, const RandomModulator&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const RandomModulator& random);

} // namespace evenflow::engine
