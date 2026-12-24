// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/heard_pitch.hpp>
#include <evenflow/engine/pitch_table.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The tuner of the voices of a pitch and gate device (TUN-3 to TUN-13): it plays the
// oscillator of a voice, listens to it, and makes the pitch table that puts output, cable and
// oscillator in tune. While it is there the device plays no notes: the tuner holds all its
// outputs. UI thread; poll() it often, some 50 times a second.
class VoiceTuner {
public:
    struct Settings {
        // Those of its voices to tune, from 0, in the order they are tuned.
        std::vector<std::size_t> voices;
        std::uint32_t input = 0; // the channel on which they are heard
        int lowest = 24;         // MIDI notes: C1
        int highest = 96;        // C7
        int step = 3;            // semitones from one point to the next
        // How late a sound comes back that goes out now.
        std::uint32_t round_trip_frames = 0;
    };

    // A note is right within this, or as near as so many tries bring it (TUN-3).
    static constexpr double right_cents = 0.5;
    static constexpr int most_tries = 4;
    // The user turns the oscillator by hand until it is within this (TUN-2).
    static constexpr double near_cents = 20.0;

    // Why a note cannot be tuned (TUN-12).
    enum class Trouble {
        nothing_heard,
        not_steady,   // it moves by moves_cents()
        does_not_move,
        wrong_way,
        octave_off,   // more than one
        beyond_span,  // the voltage it needs
    };
    enum class Step {
        by_hand,   // the voice is at 0 V: the user turns the oscillator until it is right
        measuring,
        trouble,   // at note(): the user tries again, skips it or stops
        checking,  // notes between the points are played
        done,
        comparing, // three notes of each voice are played through a table it has (TUN-11)
        compared,  // drifts() has what came of it
        stopped,   // by stop(), or as the device went away: nothing is kept
    };
    struct Point {
        int note = 0;
        double asked_volts = 0.0;
        // How far off it was, and is with what is added; none before it is measured, or
        // if it was skipped.
        std::optional<double> was_cents{};
        std::optional<double> is_cents{};
        double added = 0.0;
    };
    struct Voice {
        std::size_t voice = 0; // of the device
        std::vector<Point> points;
        // The largest error of a note between the points (TUN-7), or of the points where
        // there is none between.
        double left_cents = 0.0;

        [[nodiscard]] double was_cents() const; // the largest error before
        // Without a name; not valid with fewer than two points (TUN-12).
        [[nodiscard]] engine::PitchTable table() const;
    };

    // How a voice stands to a table that was made before (TUN-11).
    struct Drift {
        // It is right while no note is off by more than this, and the notes are off by the
        // same while no two of them are further apart.
        static constexpr double small_cents = 2.0;

        std::size_t voice = 0; // of the device
        std::vector<double> cents{};

        [[nodiscard]] bool in_tune() const;
        // By how much all are off, if it is the same: the table can be moved by that. None if
        // the voice is to be tuned again.
        [[nodiscard]] std::optional<double> all_by() const;
    };
    // `table` for an oscillator that plays all by so much higher now.
    [[nodiscard]] static engine::PitchTable moved(engine::PitchTable table, double cents);

    // Why it cannot begin, for the user; empty if it can: a voice has no pitch output, or two
    // of them have the same one, or there are fewer than two notes.
    [[nodiscard]] static std::string problem(const engine::PitchGateDevice& device,
                                             const Settings& settings);
    // The notes that an output can play, at most C1 to C7: what the tuner goes through
    // unless told otherwise.
    struct Notes {
        int lowest = 0;
        int highest = 0;
    };
    [[nodiscard]] static Notes notes_within(const engine::CvOutput& pitch,
                                            const engine::PitchGateDevice& device);

    // Begins by hand with the first voice, or is stopped() at once if the outputs or the input
    // cannot be used.
    VoiceTuner(engine::Engine& engine, const engine::PitchGateDevice& device, Settings settings);
    ~VoiceTuner();
    VoiceTuner(const VoiceTuner&) = delete;
    VoiceTuner& operator=(const VoiceTuner&) = delete;
    VoiceTuner(VoiceTuner&&) = delete;
    VoiceTuner& operator=(VoiceTuner&&) = delete;

    // Listens and goes on. True if there is something new to show.
    bool poll();

    [[nodiscard]] Step step() const noexcept { return step_; }

    // ---- By hand (TUN-2)
    // What is heard while the voice is at 0 V, and what it is to be: the reference note.
    [[nodiscard]] const std::optional<engine::HeardPitch>& heard() const noexcept { return heard_; }
    [[nodiscard]] double wanted_hz() const noexcept;
    // Measures all voices from here on.
    void go_on();

    // Compares instead: plays three notes of each voice through its table, given in the order
    // of the voices.
    void compare(std::vector<engine::PitchTable> tables);
    [[nodiscard]] const std::vector<Drift>& drifts() const noexcept { return drifts_; }

    // ---- While it measures
    [[nodiscard]] std::size_t voice() const noexcept { return voice_; } // of voices()
    [[nodiscard]] std::size_t point() const noexcept { return point_; } // of its points
    [[nodiscard]] const std::vector<Voice>& voices() const noexcept { return voices_; }
    // The note that is played, or was as there was trouble.
    [[nodiscard]] int note() const noexcept;
    [[nodiscard]] Trouble trouble() const noexcept { return trouble_; }
    [[nodiscard]] double moves_cents() const noexcept { return moves_cents_; }
    void try_again();
    void skip();
    // Lets go of the outputs, and forgets what was measured.
    void stop();

private:
    // Where a voice's outputs are among those held; none if it has none.
    struct Outputs {
        std::optional<std::size_t> pitch;
        std::optional<std::size_t> gate;
        std::optional<std::size_t> velocity;
    };
    // A voltage that was played and the pitch it gave.
    struct Played {
        double volts = 0.0;
        double octaves = 0.0; // above the reference note
    };

    [[nodiscard]] engine::OscillatorLink& link() noexcept { return engine_.oscillator_link(); }
    [[nodiscard]] double wanted_hz(double volts) const noexcept;
    // Plays the voice at a voltage. False if that is beyond the span.
    bool play(double volts);
    void set_gate(bool open);
    // Holds the outputs, once the link is free. False if they cannot be.
    bool hold_outputs();
    // Forgets what was heard, and what is on its way.
    void listen_anew();
    // What is heard once it is steady, or nothing yet; may end in trouble.
    [[nodiscard]] std::optional<engine::HeardPitch> steady_pitch(double wanted);
    void hear_by_hand();
    void begin_voice();
    void begin_point();
    // Closes the gate for a moment, plays a voltage and opens it.
    void strike(double volts);
    void hear_point(const engine::HeardPitch& pitch);
    void finish_point(double added, double cents);
    void next_point();
    void begin_check();
    // The table that the voice's notes go through while they are checked or compared.
    [[nodiscard]] engine::PitchTable checked_table() const;
    void compare_voice();
    void play_check();
    void next_check();
    void finish_voice();
    void next_voice();
    void fail(Trouble trouble, double moves_cents = 0.0);
    [[nodiscard]] double expected_addition(double asked_volts) const;
    [[nodiscard]] std::optional<Trouble> odd_answer(const Played& now) const;

    engine::Engine& engine_;
    engine::PitchGateDevice device_;
    Settings settings_;
    double sample_rate_ = 0.0;
    std::vector<Outputs> outputs_; // of each voice of the device
    std::vector<std::string> held_; // all of them
    bool holds_ = false;
    int waited_ = 0;                // polls until it does
    std::vector<Voice> voices_;
    Step step_ = Step::by_hand;
    std::size_t voice_ = 0;
    std::size_t point_ = 0;

    std::vector<float> sound_;       // heard since listen_anew(), but for what is left out
    std::size_t left_out_ = 0;       // frames still to come that are on their way since before
    bool opens_ = false;             // the gate, once those are heard
    std::size_t listened_ = 0;       // frames since listen_anew(), without those left out
    std::size_t looked_at_ = 0;      // of listened_, when a pitch was last looked for
    std::optional<double> moved_;    // the last pitch that was not steady: by how much it moves
    std::optional<engine::HeardPitch> heard_;

    int tries_ = 0;
    double volts_ = 0.0;             // that are played now
    double best_added_ = 0.0;
    std::optional<double> best_cents_;
    std::vector<Played> played_;     // of this voice, in the order they were
    std::vector<double> checks_;     // voltages asked for, between the points
    std::size_t check_ = 0;
    double largest_ = 0.0;
    std::vector<engine::PitchTable> tables_; // to compare with
    std::vector<Drift> drifts_;

    Step before_ = Step::measuring;  // the trouble
    Trouble trouble_ = Trouble::nothing_heard;
    double moves_cents_ = 0.0;
};

} // namespace evenflow::app
