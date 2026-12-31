// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

enum class GrooveId : std::uint64_t {};

// A pattern that says for each step of its grid how far what is there is moved, and how its
// velocity changes (GRV-1). It goes round and round, and has no sound of its own.
struct Groove {
    static constexpr int most_bars = 4;
    static constexpr std::size_t most_steps = 1024;

    struct Step {
        Tick move = 0; // later, or with a minus earlier; at most half a step
        int velocity = 0; // more, or with a minus less
        friend bool operator==(const Step&, const Step&) = default;
    };

    GrooveId id{}; // in a Project
    std::string name{};
    Tick step = ticks_per_quarter_note / 4;
    std::vector<Step> steps{}; // as long as it is, times `step`

    [[nodiscard]] bool valid() const noexcept;
    // Of the step that is nearest to `tick`, counted from where the groove begins; the later
    // one if two are as near.
    struct Place {
        Tick grid = 0; // where that step is
        Step step{};
    };
    [[nodiscard]] Place at(Tick tick) const noexcept;

    friend bool operator==(const Groove&, const Groove&) = default;
};

// How a clip has a groove (GRV-3), in per cent.
struct GrooveUse {
    static constexpr int least_amount = -100;
    static constexpr int most_amount = 200;

    GrooveId groove{};
    int timing = 100; // least_amount to most_amount
    int velocity = 100; // the same
    int quantize = 0; // how much of the way to the step it goes first, 0 to 100
    int random = 0; // 0 to 100, of a quarter of a step either way

    [[nodiscard]] bool valid() const noexcept;
    friend bool operator==(const GrooveUse&, const GrooveUse&) = default;
};

// The Project's amount (GRV-4) scales all timing.
inline constexpr double groove_least_amount = 0.0;
inline constexpr double groove_most_amount = 1.3;

// How far a groove moves what is at `tick`, before the Project's amount, and how much it changes
// the velocity. `drawn` is from -1 to 1, for what is random. `tick` counts from the groove's
// beginning.
struct GrooveMove {
    double ticks = 0.0;
    int velocity = 0;
};
[[nodiscard]] GrooveMove groove_move(const Groove& groove, const GrooveUse& use, Tick tick,
                                     double drawn) noexcept;

// The velocity that a note has with it.
[[nodiscard]] std::uint8_t grooved_velocity(const MidiNote& note, const Groove& groove,
                                            const GrooveUse& use, Tick begins) noexcept;

// A groove taken from `starts` (GRV-2), against a grid: for each step the mean of what is near
// it. Steps that have nothing are left as they are. It is as many whole bars long as `length`
// is, up to four; what is after them counts in too. Throws std::invalid_argument for a grid
// that a bar is not a multiple of, or has more than most_steps of.
struct GrooveStart {
    Tick start = 0;
    int velocity = 0;
};
[[nodiscard]] Groove groove_of(std::span<const GrooveStart> starts, Tick step, Tick bar,
                               Tick length, std::string name);
// Of the notes of a clip that are not switched off.
[[nodiscard]] Groove groove_of(std::span<const MidiNote> notes, Tick step, Tick bar, Tick length,
                               std::string name);

// Those that come with Evenflow: swings at 1/8 and 1/16.
[[nodiscard]] const std::vector<Groove>& factory_grooves();

} // namespace evenflow::engine
