// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Gate sequencer (TOOL-55 to TOOL-58): a kind of module (modulator.hpp).

#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>
#include <evenflow/engine/step_sequencer.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// How long a step can be: from 1/64 note to 1 bar.
inline constexpr auto gate_step_words = [] {
    std::array<SettingWord<LfoCycle>, 19> words{};
    std::copy_n(lfo_cycle_words.begin(), words.size(), words.begin());
    return words;
}();

// Rows of steps that are gates, all in one time, each with a number of steps of its own.
struct GateSequencer {
    // T for triggers
    static constexpr ModuleWords words{"gate_sequencer", "Gate Sequencer", "GSQ", 'T'};
    static constexpr bool runs_per_voice = true;
    static constexpr bool sends_notes = true;
    static constexpr double max_volts = 10.0;
    static constexpr std::size_t max_rows = 8;
    static constexpr std::size_t max_steps = 64;
    static constexpr double max_length = 2.0;
    static constexpr double min_trigger = 0.001;
    static constexpr double max_trigger = 0.1;
    static constexpr int max_repeats = 8;
    static constexpr int max_sequence = std::numeric_limits<int>::max();

    enum Setting : std::size_t { lengths, triggers, clocks, resets, note, order, count };
    enum Output : std::size_t { gate, velocity, of_a_row }; // of each row in turn

    struct Step {
        bool on = false;
        double length = 0.5; // of the step, or of each of its repeats
        bool tied = false;   // it stays on over the next step
        double chance = 1.0;
        int repeats = 1; // so many gates in it, evenly spread
        int velocity = 100;

        template <typename Self, typename Settings>
        static void describe(Self& step, Settings& settings)
        {
            settings.flag("on", step.on, false);
            settings.number("length", step.length, 0.01, 1.0);
            settings.flag("tied", step.tied, false);
            settings.number("chance", step.chance, 0.0, 1.0);
            settings.whole("repeats", step.repeats, 1, max_repeats);
            settings.whole("velocity", step.velocity, 1, 127);
        }

        friend bool operator==(const Step&, const Step&) = default;
    };
    struct Row {
        std::string name{}; // none: its number
        int pitch = 36; // of its notes
        std::vector<Step> steps = std::vector<Step>(16); // 1 to max_steps

        template <typename Self, typename Settings>
        static void describe(Self& row, Settings& settings)
        {
            settings.text("name", row.name);
            settings.whole("pitch", row.pitch, 0, 127);
            settings.each("steps", row.steps, max_steps);
        }

        friend bool operator==(const Row&, const Row&) = default;
    };

    double length = 1.0;       // by which that of each gate is multiplied
    double trigger_s = 0.005;  // how long a gate is of which nothing is left
    double clock = 0.0;        // in volts, as is the next: a step for each gate there
    double reset = 0.0;        // the next step is the first
    LfoCycle step{.bars = 0, .note = 16}; // with nothing at the clock
    StepDirection direction = StepDirection::forward;
    std::vector<Row> rows = std::vector<Row>(1); // 1 to max_rows
    // Which of the sequences its id gives it its chances are of (RND-8).
    int sequence = 0;

    template <typename Self, typename Settings>
    static void describe(Self& tool, Settings& settings)
    {
        settings.number("length", tool.length, 0.0, max_length);
        settings.number("trigger_s", tool.trigger_s, min_trigger, max_trigger);
        settings.number("clock", tool.clock, -max_volts, max_volts);
        settings.number("reset", tool.reset, -max_volts, max_volts);
        settings.word("step", tool.step, gate_step_words);
        settings.word("direction", tool.direction, step_direction_words);
        settings.each("rows", tool.rows, max_rows);
        settings.whole("sequence", tool.sequence, 0, max_sequence);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept;
    [[nodiscard]] std::size_t output_count() const noexcept { return of_a_row * rows.size(); }
    [[nodiscard]] std::string output_name(std::size_t output) const;
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return true; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t output) noexcept
    {
        return output % of_a_row == gate;
    }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const GateSequencer&, const GateSequencer&) = default;
};
void check_settings(const GateSequencer& tool);

// Where the rows of one that plays are, for its picture.
class GateSequencerPlaces {
public:
    // Any thread: the step that the row is at, from 0; none while it does not run.
    [[nodiscard]] std::optional<std::size_t> of(std::size_t row) const noexcept
    {
        const int place =
            row < places_.size() ? places_[row].load(std::memory_order_relaxed) : nowhere;
        return place != nowhere ? std::optional(static_cast<std::size_t>(place)) : std::nullopt;
    }

protected:
    GateSequencerPlaces()
    {
        for (std::atomic<int>& each : places_) {
            each.store(nowhere, std::memory_order_relaxed);
        }
    }
    ~GateSequencerPlaces() = default;
    void show(std::size_t row, std::optional<std::size_t> step) noexcept EVENFLOW_REALTIME
    {
        places_[row].store(step ? static_cast<int>(*step) : nowhere, std::memory_order_relaxed);
    }

private:
    static constexpr int nowhere = -1;
    std::array<std::atomic<int>, GateSequencer::max_rows> places_;
};

} // namespace evenflow::engine
