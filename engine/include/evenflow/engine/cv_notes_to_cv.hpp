// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/notes_to_cv.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// One of the notes that it is told of, as CV (TOOL-54). The gate is on while any note is held,
// and struck again by each note that it goes to when it starts. When the one it has ends, it
// goes to the next that is still held, without a new strike. With no note held, the pitch, the
// velocity and the random value stay.
class CvNotesToCv final : public CvModule {
public:
    enum Input : std::size_t { which, inputs };
    enum Output : std::size_t { pitch, gate, velocity, random, outputs };

    // How many starts and ends wait at most. Without room one happens at once, so that a
    // note's end is never lost.
    static constexpr std::size_t most = 1024;

    // `seed` picks the random values.
    explicit CvNotesToCv(std::uint64_t seed) noexcept : random_(seed) {}

    [[nodiscard]] static double setting_of(const NotesToCv& settings) noexcept
    {
        return static_cast<double>(settings.which)
               / static_cast<double>(note_choice_words.size() - 1);
    }

    // Between runs of the graph, on a frame of its clock. `tune` is how far above the note it
    // is, in semitones.
    void note_on(std::int64_t frame, std::uint8_t note, std::uint8_t velocity_at,
                 double tune = 0.0) noexcept EVENFLOW_REALTIME;
    // It ends once all that started it have ended it.
    void note_off(std::int64_t frame, std::uint8_t note) noexcept EVENFLOW_REALTIME;
    // On the next run: every note, and nothing that waits.
    void end_all() noexcept EVENFLOW_REALTIME;

    [[nodiscard]] CvPorts ports() const noexcept override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        if (struck_ || ends_) {
            return 0;
        }
        return count_ > 0 ? waiting_[0].frame : never;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    static constexpr std::size_t notes = MidiNote::max_pitch + 1U;
    static constexpr std::size_t none = notes;

    struct Event {
        std::int64_t frame = 0;
        std::uint8_t note = 0;
        std::uint8_t velocity = 0; // 0 where it ends
        double tune = 0.0;
    };
    struct Note {
        std::uint64_t began = 0; // in the order they started, from 1; 0 while not held
        std::size_t holds = 0;   // how many cables hold it
        double pitch = 0.0;      // these three in volts
        double velocity = 0.0;
        double random = 0.0;
    };

    void add(const Event& event) noexcept EVENFLOW_REALTIME;
    // Whether the note that is followed then has just started.
    bool carry_out(const Event& event) noexcept EVENFLOW_REALTIME;
    // Of those that are held, the one that `which_` picks, or none.
    [[nodiscard]] std::size_t picked() const noexcept EVENFLOW_REALTIME;
    void follow(std::size_t note) noexcept EVENFLOW_REALTIME;
    double draw() noexcept EVENFLOW_REALTIME;

    NoteChoice which_ = NoteChoice::recent;
    // In the order of their frames, and of one frame as they came.
    std::array<Event, most> waiting_{};
    std::size_t count_ = 0;
    std::array<Note, notes> held_{};
    std::uint64_t started_ = 0;
    std::size_t followed_ = none;
    Note at_{}; // what it puts out, held or not
    bool struck_ = false; // which the gate does not show yet
    bool ends_ = false;   // so with end_all()
    std::uint64_t random_;
};

} // namespace evenflow::engine
