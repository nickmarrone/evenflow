// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_lfo.hpp>

#include <evenflow/engine/cv_level.hpp>
#include <evenflow/engine/modulator.hpp>

#include "cv_settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>

namespace evenflow::engine {

namespace {

constexpr auto ports_in = detail::cv_ports<CvLfo::inputs>(
    std::array<std::size_t, 5>{CvLfo::waveform, CvLfo::synced, CvLfo::cycle, CvLfo::steps,
                               CvLfo::hold},
    std::array<std::size_t, 1>{CvLfo::reset});

constexpr std::size_t own_settings = CvLfo::hold + 1;
static_assert(own_settings + first_own_setting<Lfo> == LfoSetting::gate);

} // namespace

CvLfo::CvLfo(std::uint64_t seed, CvRange range, bool fast)
    : seed_(seed), ranges_{range, cv_unipolar, cv_unipolar, cv_unipolar}, fast_(fast)
{
}

CvPorts CvLfo::ports() const noexcept
{
    return {.inputs = ports_in, .outputs = ranges_, .every_frame = fast_};
}

void CvLfo::prepare(double sample_rate, std::size_t /*max_frames*/)
{
    sample_rate_ = sample_rate;
    trail_.prepare(sample_rate);
    ended_.prepare(sample_rate);
}

double CvLfo::pace(const Lfo& lfo, const ModulationTime& time) const noexcept EVENFLOW_REALTIME
{
    return lfo.synced
               ? time.ticks_per_frame / static_cast<double>(lfo.cycle.ticks(time.ticks_per_bar))
               : lfo.rate_hz / sample_rate_;
}

double CvLfo::wave(const Lfo& lfo, CvCycle place) const noexcept EVENFLOW_REALTIME
{
    place.move(lfo.phase_degrees / 360.0 + CvCycle::ahead);
    return lfo_output(lfo, place.phase, static_cast<std::uint64_t>(place.cycle), seed_);
}

std::int64_t CvLfo::turn(const Lfo& lfo, const CvCycle& place) noexcept EVENFLOW_REALTIME
{
    return place.after(lfo.phase_degrees / 360.0 + CvCycle::ahead).cycle;
}

double CvLfo::to_corner(const Lfo& lfo, CvCycle place) noexcept EVENFLOW_REALTIME
{
    place.move(lfo.phase_degrees / 360.0 + CvCycle::ahead);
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
    const CvTrail::Ends ends = trail_.plan(stretch.length(), from, to);
    const CvReading at = stretch.in(level);
    const CvReading by = stretch.in(bias);
    const CvRange& range = ranges_.front();
    stretch.out(SlopeOutput::value,
                cv_levelled(ends.from, at.from, by.from, range, CvMakes::both_ways),
                cv_levelled(ends.to, at.to, by.to, range, CvMakes::both_ways));
    put_slopes(stretch, SlopeOutput::rise, SlopeOutput::fall, ends.from, ends.to);
}

void CvLfo::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const Lfo& lfo = detail::settings_from(stretch, own_settings, settings_);
    const std::int64_t gone = stretch.elapsed();
    trail_.move(gone);
    const double now = trail_.now();
    place_.move(pace_ * static_cast<double>(gone));
    ended_.go_on(stretch);
    // Also where the song then goes back, as in a loop of whole cycles.
    bool ends = started_ && !held_ && turn(lfo, place_) > turn_;

    if (lfo.hold) {
        // Held from the start, it stays where its cycle starts.
        const double value = started_ ? now : wave(lfo, place_);
        trail_.forget();
        if (!started_) {
            before_ = lfo;
        }
        started_ = true;
        held_ = true;
        pace_ = 0.0;
        turn_ = turn(lfo, place_);
        stretch.out(SlopeOutput::end, ended_.volts(stretch));
        put(stretch, value, value);
        if (!ended_.on()) {
            stretch.rest();
        }
        return;
    }

    bool jumps = started_
                 && (lfo.waveform != before_.waveform || lfo.steps != before_.steps);
    if (lfo.synced) {
        const CvCycle there = CvCycle::in_song(lfo.cycle, stretch.time());
        jumps = jumps || (started_ && !stretch.time().starts && place_.is_off(there));
        // Rounding may have kept it from there.
        ends = ends || (started_ && !jumps && !stretch.time().starts && turn(lfo, there) == turn_ + 1);
        place_ = there;
    } else if (stretch.in(reset).rose && !held_) {
        place_ = {};
    }
    held_ = false;
    turn_ = turn(lfo, place_);

    const double cycles = pace(lfo, stretch.time());
    if (ends && cycles > 0.0) {
        ended_.strike_within(1.0 / cycles);
    }
    stretch.out(SlopeOutput::end, ended_.volts(stretch));
    const bool stands = lfo.synced && !stretch.time().playing;
    if (fast_ && cycles * sample_rate_ > Lfo::max_rate_hz) {
        stretch.cut(1);
    }
    const double corner = to_corner(lfo, place_);
    CvCycle::cut_at(stretch, corner, stands ? 0.0 : cycles);
    // In steps, up to where the next one is.
    const bool in_steps = lfo.steps >= Lfo::min_steps && takes_steps(lfo.waveform);
    Lfo plain = lfo;
    plain.jitter = 0.0;
    const double step = in_steps ? wave(plain, place_) : 0.0;
    if (in_steps && !stands) {
        CvCycle there = place_;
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
        trail_.leave(from);
    } else if (lfo.smooth > 0.0) {
        trail_.forget();
    }
    trail_.cut(stretch);

    // The waveform at the end, just before what comes there.
    const Lfo& end = detail::settings_to(stretch, own_settings, settings_);
    pace_ = stands ? 0.0 : lfo.synced ? cycles : 0.5 * (cycles + pace(end, stretch.time()));
    const CvCycle there = place_.after(CvCycle::way(stretch, corner, pace_));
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
        put(stretch, from, to);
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
    trail_ = was.trail_;
    turn_ = was.turn_;
    ended_.take_over_from(was.ended_);
}

namespace {

// Beyond Lfo::max_rate_hz it is worked out on every frame (TOOL-38).
bool beyond(const Lfo& lfo)
{
    constexpr double fastest = static_cast<double>(Tempo::max_hundredths_of_bpm) / 6000.0
                               * static_cast<double>(ticks_per_quarter_note);
    return lfo.synced ? fastest / static_cast<double>(
                                      lfo.cycle.ticks(TimeSignature{}.ticks_per_bar()))
                            > Lfo::max_rate_hz
                      : lfo.rate_hz > Lfo::max_rate_hz;
}

} // namespace

std::unique_ptr<CvModule> Lfo::module(const ModuleMaking& making) const
{
    return std::make_unique<CvLfo>(making.seed, making.range,
                                   making.rate_moves || beyond(*this));
}

} // namespace evenflow::engine
