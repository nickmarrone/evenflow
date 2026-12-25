// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_notes_to_cv.hpp>

#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

namespace {

constexpr std::array<CvInputPort, CvNotesToCv::inputs> ports_in{{{.kind = CvInputKind::choice}}};
constexpr std::array<CvRange, CvNotesToCv::outputs> ranges{cv_bipolar, cv_unipolar, cv_unipolar,
                                                           cv_bipolar};

constexpr std::array<EffectSettingChoice, note_choice_words.size()> note_choices{{
    {.word = "recent", .name = "Most Recent"},
    {.word = "lowest", .name = "Lowest"},
    {.word = "highest", .name = "Highest"},
}};
constexpr std::array<EffectSetting, CvNotesToCv::inputs> settings_in{{
    {.key = "which",
     .name = "Note",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(note_choices.size() - 1),
     .choices = note_choices},
}};

} // namespace

void check_settings(const NotesToCv& notes)
{
    detail::check_for_project(notes);
}

std::span<const EffectSetting> NotesToCv::settings() const noexcept
{
    return settings_in;
}

std::string NotesToCv::output_name(std::size_t output) const
{
    constexpr std::array<const char*, outputs> names{"Pitch", "Gate", "Velocity", "Random"};
    return output < names.size() ? names[output] : "";
}

CvPorts CvNotesToCv::ports() const noexcept
{
    return {.inputs = ports_in, .outputs = ranges};
}

void CvNotesToCv::note_on(std::int64_t frame, std::uint8_t note, std::uint8_t velocity_at,
                          double tune) noexcept EVENFLOW_REALTIME
{
    if (note < notes && velocity_at > 0) {
        add({.frame = frame, .note = note, .velocity = velocity_at, .tune = tune});
    }
}

void CvNotesToCv::note_off(std::int64_t frame, std::uint8_t note) noexcept EVENFLOW_REALTIME
{
    if (note < notes) {
        add({.frame = frame, .note = note});
    }
}

void CvNotesToCv::end_all() noexcept EVENFLOW_REALTIME
{
    count_ = 0;
    for (Note& note : held_) {
        note.began = 0;
        note.holds = 0;
    }
    followed_ = none;
    struck_ = false;
    ends_ = true;
}

void CvNotesToCv::add(const Event& event) noexcept EVENFLOW_REALTIME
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

bool CvNotesToCv::carry_out(const Event& event) noexcept EVENFLOW_REALTIME
{
    Note& note = held_[event.note];
    if (event.velocity == 0) {
        note.holds -= std::min<std::size_t>(note.holds, 1);
        if (note.holds == 0) {
            note.began = 0;
            if (followed_ == event.note) {
                follow(picked());
            }
        }
        return false;
    }
    note = {.began = ++started_,
            .holds = note.holds + 1,
            .pitch = (event.note + event.tune - 60.0) / 12.0,
            .velocity = cv_unipolar.high * (event.velocity - 1.0) / 126.0,
            .random = cv_bipolar.high * draw()};
    const std::size_t now = picked();
    follow(now);
    return now == event.note;
}

std::size_t CvNotesToCv::picked() const noexcept EVENFLOW_REALTIME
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

void CvNotesToCv::follow(std::size_t note) noexcept EVENFLOW_REALTIME
{
    followed_ = note;
    if (note != none) {
        at_ = held_[note];
    }
}

// SplitMix64, as for the voices of a track. From -1 to +1.
double CvNotesToCv::draw() noexcept EVENFLOW_REALTIME
{
    random_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t mixed = random_;
    mixed = (mixed ^ (mixed >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    mixed = (mixed ^ (mixed >> 27U)) * 0x94D049BB133111EBULL;
    mixed ^= mixed >> 31U;
    return static_cast<double>(mixed >> 11U) * 0x1.0p-52 - 1.0;
}

void CvNotesToCv::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    ends_ = false;
    const auto chosen = static_cast<NoteChoice>(std::clamp<long>(
        std::lround(stretch.in(which).from * static_cast<double>(note_choice_words.size() - 1)), 0,
        static_cast<long>(note_choice_words.size()) - 1));
    if (chosen != which_) {
        which_ = chosen;
        follow(picked());
    }
    const bool was_on = stretch.last(gate) > 0.0;
    if (struck_ && !was_on) {
        // The strike of the stretch before this one, which had no length: what else is on this
        // frame comes after it.
        struck_ = false;
        stretch.out(gate, cv_gate_volts);
        stretch.cut(0);
    } else {
        // All that is on this frame, or late, up to a note that strikes: each is heard.
        std::size_t done = 0;
        while (done < count_ && waiting_[done].frame <= stretch.frame() && !struck_) {
            struck_ = carry_out(waiting_[done++]);
        }
        std::copy(waiting_.begin() + static_cast<std::ptrdiff_t>(done),
                  waiting_.begin() + static_cast<std::ptrdiff_t>(count_), waiting_.begin());
        count_ -= done;
        if (struck_) {
            // It falls first if it was on, and is on from the next stretch on this frame.
            stretch.out(gate, 0.0);
            stretch.cut(0);
        } else {
            stretch.out(gate, followed_ != none ? cv_gate_volts : 0.0);
        }
    }
    stretch.out(pitch, at_.pitch);
    stretch.out(velocity, at_.velocity);
    stretch.out(random, at_.random);
    stretch.rest();
}

void CvNotesToCv::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvNotesToCv&>(previous);
    held_ = was.held_;
    started_ = was.started_;
    followed_ = was.followed_;
    which_ = was.which_;
    at_ = was.at_;
    struck_ = was.struck_;
    ends_ = was.ends_;
    random_ = was.random_;
}

} // namespace evenflow::engine
