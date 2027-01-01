// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The random Modulator (RND-1 to RND-8): a kind of Modulator (modulator.hpp),
// bipolar, whose motion never repeats. Its settings, as the document holds them; it
// runs as a CvRandom.

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

// RND-1, TOOL-71: how it moves.
enum class RandomAlgorithm : std::uint8_t {
    drift,      // on a curve from one random value to the next
    wander,     // the same, each value near the one before
    turbulence, // drift, with smaller and faster motion on top
    hold,       // a value at each step, held until the next
    bell,       // the same, with values near the middle more often
    shuffle,    // steps through a number of values, each once before any comes again
    loop,       // steps round a pattern of values, which changes as much as it is let
    bursts,     // stands still, and jumps about for a step now and then
    chaos,      // circles round one side and then the other
};
inline constexpr std::array<SettingWord<RandomAlgorithm>, 9> random_algorithm_words{
    {{RandomAlgorithm::drift, "drift"},
     {RandomAlgorithm::wander, "wander"},
     {RandomAlgorithm::turbulence, "turbulence"},
     {RandomAlgorithm::hold, "hold"},
     {RandomAlgorithm::bell, "bell"},
     {RandomAlgorithm::shuffle, "shuffle"},
     {RandomAlgorithm::loop, "loop"},
     {RandomAlgorithm::bursts, "bursts"},
     {RandomAlgorithm::chaos, "chaos"}}};

// Whether it goes by steps, from value to value, which Glide joins.
[[nodiscard]] constexpr bool moves_in_steps(RandomAlgorithm algorithm) noexcept
{
    return algorithm == RandomAlgorithm::hold || algorithm == RandomAlgorithm::bell
           || algorithm == RandomAlgorithm::shuffle || algorithm == RandomAlgorithm::loop;
}

// Which sequence a random Modulator plays is not a Destination; its other settings are.
struct RandomSetting {
    static constexpr std::size_t algorithm = 2;
    static constexpr std::size_t rate = 3;
    static constexpr std::size_t synced = 4;
    static constexpr std::size_t length = 5;
    static constexpr std::size_t glide = 6;
    static constexpr std::size_t step_size = 7;
    static constexpr std::size_t values = 8;
    static constexpr std::size_t change = 9;
    static constexpr std::size_t density = 10;
    static constexpr std::size_t gate = 11;
    static constexpr std::size_t count = 12;
};

struct RandomModulator {
    static constexpr ModuleWords words{"random", "Random", "RND", 'R'};
    static constexpr bool has_level_and_bias = true;
    static constexpr bool runs_per_voice = true;
    static constexpr bool hears_any_per_voice = true;
    // RND-2: steps a second, when it runs freely.
    static constexpr double min_rate_hz = 0.01;
    static constexpr double max_rate_hz = 20.0;
    static constexpr double default_rate_hz = 1.0;
    // RND-4.
    static constexpr double min_step_size = 0.01;
    static constexpr double default_step_size = 0.25;
    static constexpr int max_values = 64;
    static constexpr int max_sequence = std::numeric_limits<int>::max();

    RandomAlgorithm algorithm = RandomAlgorithm::drift;
    // RND-2: the length of a step, in step with the transport, or a rate of its own.
    // Each is kept while the other is used.
    bool synced = true;
    LfoCycle length{.bars = 0, .note = 2};
    double rate_hz = default_rate_hz;
    // RND-3, from 0 to 1, for those that go by steps: the part of each step spent going from
    // the value before.
    double glide = 0.0;
    // RND-4, for Wander: the furthest a value is from the one before, as a part of
    // the whole range.
    double step_size = default_step_size;
    // How many Shuffle goes through, 2 or more, and how long Loop's pattern is.
    int values = 8;
    double change = 0.0;   // for Loop, from 0 to 1: the chance that a value is another next time
    double density = 0.25; // for Bursts, from 0 to 1: the part of the steps that are one
    // RND-8: which of the sequences its id gives it plays; reseeding picks another.
    int sequence = 0;

    template <typename Self, typename Settings>
    static void describe(Self& random, Settings& settings)
    {
        // In the order of its table; what is no Destination comes after those.
        settings.word("algorithm", random.algorithm, random_algorithm_words);
        settings.number("rate_hz", random.rate_hz, min_rate_hz, max_rate_hz);
        settings.flag("synced", random.synced, true);
        settings.word("length", random.length, lfo_cycle_words);
        settings.number("glide", random.glide, 0.0, 1.0);
        settings.number("step_size", random.step_size, min_step_size, 1.0);
        settings.whole("values", random.values, 1, max_values);
        settings.number("change", random.change, 0.0, 1.0);
        settings.number("density", random.density, 0.0, 1.0);
        settings.whole("sequence", random.sequence, 0, max_sequence);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static constexpr std::size_t output_count() noexcept { return 1; }
    [[nodiscard]] std::string output_name(std::size_t) const { return {}; }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t) noexcept { return false; }
    static constexpr bool drawn_by_notes = true; // each has other values
    [[nodiscard]] static constexpr std::size_t started_by() noexcept { return RandomSetting::gate; }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const RandomModulator&, const RandomModulator&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const RandomModulator& random);

} // namespace evenflow::engine
