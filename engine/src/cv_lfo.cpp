// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_lfo.hpp>

#include <evenflow/engine/cv_level.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/modulator.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace evenflow::engine {

namespace {

// How long a change that would click takes.
constexpr double leave_seconds = 0.005;

// A little ahead, so that rounding never makes an edge a frame late: much less than a frame,
// even in the longest cycle.
constexpr double ahead = 2.0e-9;

constexpr std::array<CvInputPort, CvLfo::inputs> ports_in = [] {
    std::array<CvInputPort, CvLfo::inputs> all{};
    all.fill({.kind = CvInputKind::control});
    for (const std::size_t choice :
         {CvLfo::waveform, CvLfo::synced, CvLfo::cycle, CvLfo::steps, CvLfo::hold}) {
        all[choice].kind = CvInputKind::choice;
    }
    all[CvLfo::reset].kind = CvInputKind::gate;
    return all;
}();

// The first input is the LFO's first setting of its own.
constexpr std::size_t first_setting = LfoSetting::waveform;
static_assert(CvLfo::hold + first_setting == LfoSetting::hold);

} // namespace

CvLfo::CvLfo(std::uint64_t seed, CvRange range, bool fast)
    : seed_(seed), range_(range), fast_(fast)
{
}

std::vector<double> CvLfo::settings_of(const Lfo& lfo, double level_at, double bias_at)
{
    const Modulator modulator{.kind = lfo};
    const auto settings = modulator_settings(modulator.kind);
    std::vector<double> all(inputs, 0.0);
    for (std::size_t n = 0; n <= hold; ++n) {
        const std::size_t setting = n + first_setting;
        all[n] = settings[setting].range().travel_of(modulator_setting(modulator, setting));
    }
    all[level] = level_at;
    all[bias] = 0.5 * (bias_at + 1.0);
    return all;
}

CvPorts CvLfo::ports() const noexcept
{
    return {.inputs = ports_in, .outputs = {&range_, 1}, .every_frame = fast_};
}

void CvLfo::prepare(double sample_rate)
{
    sample_rate_ = sample_rate;
    leave_frames_ = std::max<std::int64_t>(1, std::llround(leave_seconds * sample_rate));
}

void CvLfo::Place::move(double cycles) noexcept EVENFLOW_REALTIME
{
    phase += cycles;
    const double ended = std::floor(phase);
    phase -= ended;
    cycle += static_cast<std::int64_t>(ended);
}

Lfo CvLfo::read(const CvStretch& stretch, bool at_end) noexcept EVENFLOW_REALTIME
{
    Lfo lfo;
    const auto settings = modulator_settings_of_lfo();
    for (std::size_t n = 0; n <= hold; ++n) {
        const CvReading in = stretch.in(n);
        const bool moves = at_end && ports_in[n].kind == CvInputKind::control;
        const std::size_t setting = n + first_setting;
        set_modulator_setting(lfo, setting,
                              settings[setting].range().value_at(moves ? in.to : in.from));
    }
    return lfo;
}

double CvLfo::pace(const Lfo& lfo, const ModulationTime& time) const noexcept EVENFLOW_REALTIME
{
    return lfo.synced
               ? time.ticks_per_frame / static_cast<double>(lfo.cycle.ticks(time.ticks_per_bar))
               : lfo.rate_hz / sample_rate_;
}

CvLfo::Place CvLfo::in_song(const Lfo& lfo, const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    const Tick length = lfo.cycle.ticks(time.ticks_per_bar);
    const Tick tick = time.counted(lfo.cycle.bars > 0);
    Place place{.phase = (static_cast<double>(tick % length) + time.into_tick)
                         / static_cast<double>(length),
                .cycle = tick / length};
    place.move(0.0);
    return place;
}

double CvLfo::wave(const Lfo& lfo, Place place) const noexcept EVENFLOW_REALTIME
{
    place.move(lfo.phase_degrees / 360.0 + ahead);
    return lfo_output(lfo, place.phase, static_cast<std::uint64_t>(place.cycle), seed_);
}

double CvLfo::to_corner(const Lfo& lfo, Place place) noexcept EVENFLOW_REALTIME
{
    place.move(lfo.phase_degrees / 360.0 + ahead);
    const double at = place.phase;
    // Where the cycle ends, all of them may have one.
    double next = 1.0;
    const auto corner = [&](double where) noexcept EVENFLOW_REALTIME {
        if (where > at) {
            next = std::min(next, where);
        }
    };
    const double first = 0.5 + 0.5 * lfo.shape;
    if (lfo.waveform == LfoWaveform::square) {
        corner(first);
    } else if (lfo.waveform == LfoWaveform::triangle) {
        corner(0.5 * first);
        corner(1.0 - 0.5 * first);
    }
    if (lfo.jitter > 0.0) {
        corner((std::floor(at * 8.0) + 1.0) / 8.0);
    }
    return next - at;
}

void CvLfo::put(CvStretch& stretch, double from, double to) noexcept EVENFLOW_REALTIME
{
    from_ = from;
    to_ = to;
    length_ = stretch.length();
    const CvReading at = stretch.in(level);
    const CvReading by = stretch.in(bias);
    stretch.out(0, cv_levelled(from, at.from, by.from, range_),
                cv_levelled(to, at.to, by.to, range_));
}

void CvLfo::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const Lfo lfo = read(stretch, false);
    const std::int64_t gone = stretch.elapsed();
    // Where the output is.
    const double now = length_ == 0 ? to_
                                    : from_
                                          + (to_ - from_)
                                                * static_cast<double>(std::min(gone, length_))
                                                / static_cast<double>(length_);
    if (leaving_for_ > 0) {
        const std::int64_t left = std::max<std::int64_t>(0, leaving_for_ - gone);
        leaving_ *= static_cast<double>(left) / static_cast<double>(leaving_for_);
        leaving_for_ = left;
    }
    place_.move(pace_ * static_cast<double>(gone));

    if (lfo.hold) {
        // Held from the start, it stays where its cycle starts.
        const double value = started_ ? now : wave(lfo, place_);
        if (!started_) {
            before_ = lfo;
        }
        started_ = true;
        held_ = true;
        pace_ = 0.0;
        put(stretch, value, value);
        return;
    }

    bool jumps = started_
                 && (lfo.waveform != before_.waveform || lfo.steps != before_.steps);
    if (lfo.synced) {
        const Place there = in_song(lfo, stretch.time());
        const double moved = static_cast<double>(there.cycle - place_.cycle)
                             + (there.phase - place_.phase);
        jumps = jumps || (started_ && !stretch.time().starts && std::abs(moved) > 1.0e-6);
        place_ = there;
    } else if (stretch.in(reset).rose && !held_) {
        place_ = {};
    }
    held_ = false;

    const double cycles = pace(lfo, stretch.time());
    const bool stands = lfo.synced && !stretch.time().playing;
    if (fast_ && cycles * sample_rate_ > Lfo::max_rate_hz) {
        stretch.cut(1);
    }
    const double corner = to_corner(lfo, place_);
    if (!stands && corner < cycles * static_cast<double>(stretch.length())) {
        // To the last frame before it, and from there over it to the next.
        stretch.cut(std::max<std::int64_t>(
            1, static_cast<std::int64_t>(std::floor(corner / cycles + 1.0e-6))));
    }
    // In steps, up to where the next one is.
    const bool in_steps = lfo.steps >= Lfo::min_steps && takes_steps(lfo.waveform);
    Lfo plain = lfo;
    plain.jitter = 0.0;
    const double step = in_steps ? wave(plain, place_) : 0.0;
    if (in_steps && !stands) {
        Place there = place_;
        for (std::int64_t frame = 1; frame < stretch.length(); ++frame) {
            there.move(cycles);
            if (wave(plain, there) != step) {
                stretch.cut(frame);
            }
        }
    }

    // What it is after Smooth, and how far that lets it go in a frame.
    const double furthest = lfo.smooth > 0.0 ? 4.0 * cycles / lfo.smooth
                                             : std::numeric_limits<double>::infinity();
    const double from = wave(lfo, place_);
    if (jumps && lfo.smooth <= 0.0) {
        leaving_ = now - from;
        leaving_for_ = leave_frames_;
    } else if (lfo.smooth > 0.0) {
        leaving_for_ = 0;
    }
    if (leaving_for_ > 0) {
        stretch.cut(leaving_for_);
    }

    // The waveform at the end, just before what comes there.
    const Lfo end = read(stretch, true);
    pace_ = stands ? 0.0 : lfo.synced ? cycles : 0.5 * (cycles + pace(end, stretch.time()));
    Place there = place_;
    there.move(std::max(0.0, std::min(pace_ * static_cast<double>(stretch.length()),
                                      corner - 2.0 * ahead)));
    double to = 0.0;
    if (in_steps) {
        Lfo wanders = end;
        wanders.jitter = 1.0;
        to = end.jitter > 0.0 ? step + end.jitter * (wave(wanders, there) - step) : step;
    } else {
        to = wave(end, there);
    }

    if (lfo.smooth > 0.0 && started_) {
        const double slope = stretch.length() > 0
                                 ? (to - from) / static_cast<double>(stretch.length())
                                 : 0.0;
        const double behind = from - now;
        const bool up = behind > 0.0 || (behind == 0.0 && slope > 0.0);
        const double most = up ? furthest : -furthest;
        // It goes as fast as it may until it is there.
        const double closing = most - slope;
        if (behind != 0.0 || std::abs(slope) > furthest) {
            const double frames = closing == 0.0 ? -1.0 : behind / closing;
            const auto length = static_cast<double>(stretch.length());
            const double caught = behind != 0.0 && frames >= 0.0 && frames < length
                                      ? std::max(1.0, std::ceil(frames))
                                      : length;
            stretch.cut(static_cast<std::int64_t>(caught));
            const double wave_there = from + slope * static_cast<double>(stretch.length());
            const double reached = now + most * static_cast<double>(stretch.length());
            const bool there_now = behind != 0.0 && frames >= 0.0 && frames <= caught;
            put(stretch, now, there_now ? wave_there : reached);
        } else {
            put(stretch, now, to);
        }
    } else {
        const double left =
            leaving_for_ > 0 ? leaving_
                                   * static_cast<double>(leaving_for_ - stretch.length())
                                   / static_cast<double>(leaving_for_)
                             : 0.0;
        put(stretch, from + (leaving_for_ > 0 ? leaving_ : 0.0), to + left);
    }
    before_ = lfo;
    started_ = true;
}

void CvLfo::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvLfo&>(previous);
    started_ = was.started_;
    held_ = was.held_;
    place_ = was.place_;
    pace_ = was.pace_;
    before_ = was.before_;
    from_ = was.from_;
    to_ = was.to_;
    length_ = was.length_;
    leaving_ = was.leaving_;
    leaving_for_ = was.leaving_for_;
}

} // namespace evenflow::engine
