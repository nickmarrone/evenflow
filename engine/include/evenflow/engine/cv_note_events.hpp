// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Notes at the modules of the patch (TOOL-49): how one makes them, and how one is told of them.

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/notes_to_cv.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace evenflow::engine {

// A note that starts or ends, on a frame of the graph's clock.
struct CvNoteEvent {
    std::int64_t frame = 0;
    double pitch = 0.0;        // a MIDI note, also between two of them (TOOL-53)
    std::uint8_t velocity = 0; // from 1 to 127; 0 where it ends
    [[nodiscard]] bool starts() const noexcept { return velocity > 0; }
};

// What a module has made, in order, until all that take it have. Each of those counts for
// itself how much it has had.
class CvNoteLog {
public:
    static constexpr std::size_t most = 512;

    // One that finds no room for its end, and for those of the others that sound, does not start.
    [[nodiscard]] bool has_room(std::size_t events) const noexcept EVENFLOW_REALTIME
    {
        return count_ + events <= most;
    }
    void add(const CvNoteEvent& event) noexcept EVENFLOW_REALTIME
    {
        if (count_ < most) {
            events_[count_++] = event;
        }
    }

    // How many there have been.
    [[nodiscard]] std::uint64_t written() const noexcept EVENFLOW_REALTIME
    {
        return dropped_ + count_;
    }
    [[nodiscard]] std::span<const CvNoteEvent> events() const noexcept EVENFLOW_REALTIME
    {
        return std::span<const CvNoteEvent>(events_).first(count_);
    }
    // Those after the first `had` that there have been.
    [[nodiscard]] std::span<const CvNoteEvent> after(std::uint64_t had) const noexcept
        EVENFLOW_REALTIME
    {
        return events().subspan(had > dropped_ ? std::min<std::uint64_t>(had - dropped_, count_)
                                               : 0);
    }
    // All have had the first `had`.
    void drop(std::uint64_t had) noexcept EVENFLOW_REALTIME
    {
        const std::span<const CvNoteEvent> left = after(had);
        dropped_ = written() - left.size();
        count_ = left.size();
        std::copy(left.begin(), left.end(), events_.begin());
    }
    void take_over_from(const CvNoteLog& previous) noexcept EVENFLOW_REALTIME
    {
        dropped_ = previous.dropped_;
        count_ = previous.count_;
        std::copy_n(previous.events_.begin(), count_, events_.begin());
    }

private:
    std::array<CvNoteEvent, most> events_{};
    std::size_t count_ = 0;
    std::uint64_t dropped_ = 0;
};

// A module that makes notes.
class CvMakesNotes {
public:
    [[nodiscard]] CvNoteLog& made() noexcept EVENFLOW_REALTIME { return made_; }
    [[nodiscard]] const CvNoteLog& made() const noexcept EVENFLOW_REALTIME { return made_; }

protected:
    CvMakesNotes() = default;
    ~CvMakesNotes() = default;

private:
    CvNoteLog made_;
};

// Notes of up to `Count` voices of a module, of which some may be at one pitch. That is one note
// then, which ends with the last of them.
template <std::size_t Count>
class CvSentNotes {
public:
    // Ends the one that the voice has. Where another has the pitch already, it is struck again
    // if `again`.
    void start(CvNoteLog& log, std::size_t voice, std::int64_t frame, double pitch,
               std::uint8_t velocity, bool again) noexcept EVENFLOW_REALTIME
    {
        end(log, voice, frame);
        if (const bool sounding = sounds(pitch); !sounding || again) {
            const auto held = static_cast<std::size_t>(
                std::ranges::count_if(sent_, [](const Sent& each) noexcept EVENFLOW_REALTIME {
                    return each.on;
                }));
            if (!log.has_room(held + 3)) {
                return;
            }
            if (sounding) {
                log.add({.frame = frame, .pitch = pitch, .velocity = 0});
            }
            log.add({.frame = frame, .pitch = pitch, .velocity = velocity});
        }
        sent_[voice] = {.on = true, .pitch = pitch};
    }
    void end(CvNoteLog& log, std::size_t voice, std::int64_t frame) noexcept EVENFLOW_REALTIME
    {
        Sent& sent = sent_[voice];
        if (std::exchange(sent.on, false) && !sounds(sent.pitch)) {
            log.add({.frame = frame, .pitch = sent.pitch, .velocity = 0});
        }
    }

private:
    struct Sent {
        bool on = false;
        double pitch = 0.0;
    };
    [[nodiscard]] bool sounds(double pitch) const noexcept EVENFLOW_REALTIME
    {
        return std::ranges::any_of(sent_, [pitch](const Sent& each) noexcept EVENFLOW_REALTIME {
            return each.on && each.pitch == pitch;
        });
    }

    std::array<Sent, Count> sent_{};
};

// The notes that a module is told of, and which of them it puts out as CV: its gate is on while
// any is held, and struck again by each note that it goes to when that starts. When the one it
// has ends, it goes to the next that is still held, without a new strike. With no note held, the
// pitch and the velocity stay.
class CvHeldNotes {
public:
    // How many starts and ends wait at most. Without room one happens at once, so that a
    // note's end is never lost.
    static constexpr std::size_t most = 1024;

    // Between runs of the graph, on a frame of its clock. `tune` is how far above the note it
    // is, in semitones.
    void note_on(std::int64_t frame, std::uint8_t note, std::uint8_t velocity,
                 double tune = 0.0) noexcept EVENFLOW_REALTIME;
    // It ends once all that started it have ended it.
    void note_off(std::int64_t frame, std::uint8_t note) noexcept EVENFLOW_REALTIME;
    // On the next run: every note, and nothing that waits.
    void end_all() noexcept EVENFLOW_REALTIME;

protected:
    CvHeldNotes() = default;
    CvHeldNotes(const CvHeldNotes&) = default;
    CvHeldNotes& operator=(const CvHeldNotes&) = default;
    ~CvHeldNotes() = default;

    static constexpr std::size_t notes = MidiNote::max_pitch + 1U;

    // What it puts out of a note, in volts.
    struct Volts {
        double pitch = 0.0;
        double velocity = 0.0;
        double random = 0.0;
    };
    // A note starts, or ends for good. The first may change what is put out of it.
    virtual void starts(std::int64_t /*frame*/, std::uint8_t /*note*/, std::uint8_t /*velocity*/,
                        Volts& /*volts*/) noexcept EVENFLOW_REALTIME
    {}
    virtual void ends(std::int64_t /*frame*/, std::uint8_t /*note*/) noexcept EVENFLOW_REALTIME {}

    // For wakes_at().
    [[nodiscard]] std::int64_t next_note() const noexcept EVENFLOW_REALTIME
    {
        if (struck_ || ends_) {
            return 0;
        }
        return count_ > 0 ? waiting_[0].frame : CvModule::never;
    }
    void choose(NoteChoice which) noexcept EVENFLOW_REALTIME;
    // In a run: all that is on its frame. Whether the gate is on in the stretch, which may be
    // cut to no time, so that it is struck again; `was_on` is what it was before.
    bool hear(CvStretch& stretch, bool was_on) noexcept EVENFLOW_REALTIME;
    // The same where the gate is not shown.
    void hear_unshown(std::int64_t frame) noexcept EVENFLOW_REALTIME;
    // Whether there has been a note, and what is put out of the one it has or had last.
    [[nodiscard]] bool has_played() const noexcept EVENFLOW_REALTIME { return started_ > 0; }
    [[nodiscard]] const Volts& at() const noexcept EVENFLOW_REALTIME { return at_; }
    void take_over_notes(const CvHeldNotes& previous) noexcept EVENFLOW_REALTIME;

private:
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
        Volts volts;
    };

    void add(const Event& event) noexcept EVENFLOW_REALTIME;
    // Those up to `frame`, or up to one that strikes if that is asked for.
    void carry_out(std::int64_t frame, bool to_strike) noexcept EVENFLOW_REALTIME;
    // Whether the note that is followed then has just started.
    bool carry_out(const Event& event) noexcept EVENFLOW_REALTIME;
    // Of those that are held, the one that `which_` picks, or none.
    [[nodiscard]] std::size_t picked() const noexcept EVENFLOW_REALTIME;
    void follow(std::size_t note) noexcept EVENFLOW_REALTIME;

    NoteChoice which_ = NoteChoice::recent;
    // In the order of their frames, and of one frame as they came.
    std::array<Event, most> waiting_{};
    std::size_t count_ = 0;
    std::array<Note, notes> held_{};
    std::uint64_t started_ = 0;
    std::size_t followed_ = none;
    Volts at_{};          // what it puts out, held or not
    bool struck_ = false; // which the gate does not show yet
    bool ends_ = false;   // so with end_all()
};

} // namespace evenflow::engine
