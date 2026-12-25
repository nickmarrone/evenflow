// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_note_events.hpp>

namespace evenflow::engine {

void CvHeldNotes::note_on(std::int64_t frame, std::uint8_t note, std::uint8_t velocity,
                          double tune) noexcept EVENFLOW_REALTIME
{
    if (note < notes && velocity > 0) {
        add({.frame = frame, .note = note, .velocity = velocity, .tune = tune});
    }
}

void CvHeldNotes::note_off(std::int64_t frame, std::uint8_t note) noexcept EVENFLOW_REALTIME
{
    if (note < notes) {
        add({.frame = frame, .note = note});
    }
}

void CvHeldNotes::end_all() noexcept EVENFLOW_REALTIME
{
    count_ = 0;
    for (std::size_t n = 0; n < notes; ++n) {
        if (held_[n].began > 0) {
            ends(0, static_cast<std::uint8_t>(n));
        }
        held_[n].began = 0;
        held_[n].holds = 0;
    }
    followed_ = none;
    struck_ = false;
    ends_ = true;
}

void CvHeldNotes::add(const Event& event) noexcept EVENFLOW_REALTIME
{
    if (count_ == waiting_.size()) {
        struck_ = carry_out(event) || struck_;
        return;
    }
    std::size_t place = count_++;
    for (; place > 0 && waiting_[place - 1].frame > event.frame; --place) {
        waiting_[place] = waiting_[place - 1];
    }
    waiting_[place] = event;
}

void CvHeldNotes::carry_out(std::int64_t frame, bool to_strike) noexcept EVENFLOW_REALTIME
{
    std::size_t done = 0;
    while (done < count_ && waiting_[done].frame <= frame && !(to_strike && struck_)) {
        struck_ = carry_out(waiting_[done++]) || struck_;
    }
    std::copy(waiting_.begin() + static_cast<std::ptrdiff_t>(done),
              waiting_.begin() + static_cast<std::ptrdiff_t>(count_), waiting_.begin());
    count_ -= done;
}

bool CvHeldNotes::carry_out(const Event& event) noexcept EVENFLOW_REALTIME
{
    Note& note = held_[event.note];
    if (event.velocity == 0) {
        const bool was_held = note.holds > 0;
        note.holds -= was_held ? 1 : 0;
        if (was_held && note.holds == 0) {
            note.began = 0;
            ends(event.frame, event.note);
            if (followed_ == event.note) {
                follow(picked());
            }
        }
        return false;
    }
    note = {.began = ++started_,
            .holds = note.holds + 1,
            .volts = {.pitch = (event.note + event.tune - 60.0) / 12.0,
                      .velocity = cv_unipolar.high * (event.velocity - 1.0) / 126.0}};
    starts(event.frame, event.note, event.velocity, note.volts);
    const std::size_t now = picked();
    follow(now);
    return now == event.note;
}

std::size_t CvHeldNotes::picked() const noexcept EVENFLOW_REALTIME
{
    std::size_t best = none;
    for (std::size_t n = 0; n < notes; ++n) {
        if (held_[n].began == 0) {
            continue;
        }
        const bool better = best == none || which_ == NoteChoice::highest
                            || (which_ == NoteChoice::recent && held_[n].began > held_[best].began);
        best = better ? n : best;
    }
    return best;
}

void CvHeldNotes::follow(std::size_t note) noexcept EVENFLOW_REALTIME
{
    followed_ = note;
    if (note != none) {
        at_ = held_[note].volts;
    }
}

void CvHeldNotes::choose(NoteChoice which) noexcept EVENFLOW_REALTIME
{
    if (which != which_) {
        which_ = which;
        follow(picked());
    }
}

bool CvHeldNotes::hear(CvStretch& stretch, bool was_on) noexcept EVENFLOW_REALTIME
{
    ends_ = false;
    if (struck_ && !was_on) {
        // The strike of the stretch before this one, which had no length: what else is on this
        // frame comes after it.
        struck_ = false;
        stretch.cut(0);
        return true;
    }
    // What is late, for want of room in a block that was full of notes, is caught up with at
    // once, as one strike. Then all that is on this frame, up to a note that strikes: each is
    // heard.
    carry_out(stretch.frame() - 1, false);
    carry_out(stretch.frame(), true);
    if (struck_) {
        // It falls first if it was on, and is on from the next stretch on this frame.
        stretch.cut(0);
        return false;
    }
    return followed_ != none;
}

void CvHeldNotes::hear_unshown(std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    carry_out(frame, false);
    struck_ = ends_ = false;
}

void CvHeldNotes::take_over_notes(const CvHeldNotes& previous) noexcept EVENFLOW_REALTIME
{
    which_ = previous.which_;
    count_ = previous.count_;
    std::copy_n(previous.waiting_.begin(), count_, waiting_.begin());
    held_ = previous.held_;
    started_ = previous.started_;
    followed_ = previous.followed_;
    at_ = previous.at_;
    struck_ = previous.struck_;
    ends_ = previous.ends_;
}

} // namespace evenflow::engine
