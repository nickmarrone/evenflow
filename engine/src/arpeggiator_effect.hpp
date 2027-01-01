// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Arpeggiator (ARP-1 to ARP-4): plays the notes that are held one after another, in steps.
//
// While the transport plays, steps in note values lie on its bars, so a key that is pressed
// between two waits for the next. Otherwise they are counted from the first key, or from where
// they start again.

#include "note_chance.hpp"
#include "note_effect.hpp"

#include <evenflow/engine/effects.hpp>

#include <limits>

namespace evenflow::engine {

class ArpeggiatorEffect final : public NoteEffect {
public:
    void process(std::span<const LiveMidiEvent> in, const NoteTime& time,
                 std::span<const double> settings,
                 NoteWriter& out) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::optional<std::size_t> step() const noexcept EVENFLOW_REALTIME override
    {
        return key_count_ > 0 ? std::optional(on_step_) : std::nullopt;
    }
    void reset() noexcept EVENFLOW_REALTIME override;

private:
    static constexpr double never = std::numeric_limits<double>::infinity();
    static constexpr std::size_t pitches = MidiNote::max_pitch + 1U;

    // What counts the steps.
    enum class Clock : std::uint8_t { none, bars, ticks, seconds };
    // The settings of a block.
    struct Settings {
        std::size_t order = 0;
        std::size_t octaves = 1;
        double step = 0.0; // how long one is, in ticks or, with Clock::seconds, in seconds
        double first_share = 0.5; // of two steps
        double gate = 1.0;
        std::size_t repeats = 1;
        bool hold = false;
        std::size_t start_again = 0;
        bool pattern = false;
        std::size_t steps = 1;
        std::span<const double> pattern_values;
    };
    struct PatternStep {
        bool on = true;
        double velocity = 1.0;
        int octave = 0;
        bool tie = false;
    };
    struct Key {
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        double tune = 0.0;
        bool down = false; // else it is kept by Hold
    };
    struct Sounding {
        bool on = false;
        bool open = false; // a tie goes on with it: it has no end yet
        bool in_ticks = true;
        double left = 0.0; // from the first frame of the block
    };
    // The next step, in frames of the block, which may be behind its end.
    struct Step {
        double at = never;
        double lasts = 0.0;       // as Settings::step is counted
        std::int64_t index = 0;   // from where the bars begin, with Clock::bars
        double tick = 0.0;        // the same
        bool last_of_bar = false; // the one after it starts again with the bar
    };

    [[nodiscard]] static Settings read(std::span<const double> values,
                                       const NoteTime& time) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static PatternStep pattern_step(const Settings& s, std::size_t index) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] bool with_bars(const Settings& s, const NoteTime& time) const noexcept
        EVENFLOW_REALTIME;

    void press(const LiveMidiEvent& event, const Settings& s, const NoteTime& time) noexcept
        EVENFLOW_REALTIME;
    void release(std::uint8_t pitch, std::uint32_t frame, const Settings& s,
                 NoteWriter& out) noexcept EVENFLOW_REALTIME;
    void remove_key(std::size_t place) noexcept EVENFLOW_REALTIME;
    // The first step is the next, and is on `frame` if nothing else says when.
    void start_again(std::uint32_t frame, const NoteTime& time) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] double per_frame(const NoteTime& time) const noexcept EVENFLOW_REALTIME
    {
        return clock_ == Clock::seconds ? time.seconds_per_frame : time.ticks_per_frame;
    }
    [[nodiscard]] Step next_step(const Settings& s, const NoteTime& time) const noexcept
        EVENFLOW_REALTIME;
    // Plays all that is due before `frame`.
    void run_until(std::uint32_t frame, const Settings& s, const NoteTime& time,
                   NoteWriter& out) noexcept EVENFLOW_REALTIME;
    void play(const Step& step, std::uint32_t frame, const Settings& s, const NoteTime& time,
              NoteWriter& out) noexcept EVENFLOW_REALTIME;
    // Which of `count` places the next note is at.
    [[nodiscard]] std::size_t next_place(std::size_t count, const Settings& s) noexcept
        EVENFLOW_REALTIME;

    void end(std::size_t pitch, std::uint32_t frame, NoteWriter& out) noexcept EVENFLOW_REALTIME;
    void end_open(std::uint32_t frame, NoteWriter& out) noexcept EVENFLOW_REALTIME;

    std::array<Key, pitches> keys_{}; // the first key_count_ of them, as they were pressed
    std::array<std::uint8_t, pitches> by_pitch_{}; // their places, the lowest first
    std::size_t key_count_ = 0;
    std::array<Sounding, pitches> sounding_{};

    Clock clock_ = Clock::none;
    double next_ = 0.0;          // of its own clock, from the first frame of the block
    bool second_of_two_ = false; // that one is
    double next_bar_ = never;    // in ticks, where its own clock starts again with the bar
    // With Clock::bars: the step played last, and where the block is thought to begin.
    double last_tick_ = -never;
    std::int64_t last_index_ = 0;
    double expected_tick_ = -never;

    std::size_t step_ = 0;   // of the pattern, since it started again
    std::size_t on_step_ = 0; // that it played last
    std::size_t played_ = 0; // notes since then
    std::size_t place_ = 0;  // of the last of them
    NoteChance chance_;
};

} // namespace evenflow::engine
