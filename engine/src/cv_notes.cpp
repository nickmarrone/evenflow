// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_notes.hpp>

#include <evenflow/engine/modulation.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::engine {

namespace {

constexpr std::array<CvInputPort, CvNotes::inputs> ports_in{{{.kind = CvInputKind::voltage},
                                                             {.kind = CvInputKind::gate},
                                                             {.kind = CvInputKind::voltage}}};

constexpr double semitones = 12.0; // in a volt

// So far from a note, in semitones, the pitch is that of another: a little more than half the
// way, so that one that wavers in the middle does not start a note each time.
constexpr double leaves_at = 0.6;
constexpr double slack = 1.0e-9; // rounding

double note_at(double volts) noexcept EVENFLOW_REALTIME
{
    return NoteValueSource::middle_pitch + semitones * volts;
}

} // namespace

CvPorts CvNotes::ports() const noexcept
{
    return {.inputs = ports_in};
}

void CvNotes::start(std::int64_t frame, double volts, double velocity_volts) noexcept
    EVENFLOW_REALTIME
{
    constexpr double softest = 1.0; // 0 is the end of a note
    constexpr double hardest = 127.0;
    const double at = std::clamp(note_at(volts), 0.0, hardest);
    const double hard =
        with_velocity_
            ? std::clamp(hardest * velocity_volts / cv_unipolar.high, softest, hardest)
            : usual_velocity;
    // Room for its end too, and for that of the note before.
    if (count_ + 2 > most) {
        return;
    }
    events_[count_++] = {.frame = frame,
                         .pitch = at,
                         .velocity = static_cast<std::uint8_t>(std::lround(hard))};
    sounds_ = true;
    semitone_ = static_cast<int>(std::lround(at));
    started_ = at;
}

void CvNotes::end(std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    if (sounds_ && count_ < most) {
        events_[count_++] = {.frame = frame, .pitch = started_, .velocity = 0};
        sounds_ = false;
    }
}

void CvNotes::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const CvReading volts = stretch.in(pitch);
    const CvReading held = stretch.in(gate);
    const double now = note_at(volts.from);
    if (gated_ && (!held.on || held.rose)) {
        end(stretch.frame());
    }
    if (gated_ && !held.on) {
        stretch.rest();
        return;
    }
    if (sounds_ && std::abs(now - semitone_) >= leaves_at - slack) {
        end(stretch.frame());
    }
    if (!sounds_) {
        start(stretch.frame(), volts.from, stretch.in(velocity).from);
    }
    // Where the line gets to another semitone, the next stretch starts.
    const double later = note_at(volts.to);
    const double edge = semitone_ + (later > now ? leaves_at : -leaves_at);
    if (later != now && (later > now ? later >= edge : later <= edge)) {
        const double part = (edge - now) / (later - now);
        stretch.cut(std::max<std::int64_t>(
            1, static_cast<std::int64_t>(
                   std::ceil(part * static_cast<double>(stretch.length()) - slack))));
    }
    stretch.rest();
}

void CvNotes::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvNotes&>(previous);
    sounds_ = was.sounds_;
    semitone_ = was.semitone_;
    started_ = was.started_;
}

} // namespace evenflow::engine
