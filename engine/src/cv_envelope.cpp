// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_envelope.hpp>

#include <evenflow/engine/cv_level.hpp>
#include <evenflow/engine/lfo.hpp>

#include "cv_settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace evenflow::engine {

namespace {

constexpr auto ports_in = detail::cv_ports<CvEnvelope::inputs>(
    std::array<std::size_t, 4>{CvEnvelope::mode, CvEnvelope::loop, CvEnvelope::from_zero,
                               CvEnvelope::legato},
    std::array<std::size_t, 1>{CvEnvelope::gate},
    std::array<std::size_t, 1>{CvEnvelope::velocity});

constexpr std::size_t own_settings = CvEnvelope::legato + 1;
static_assert(own_settings + detail::first_own_setting == EnvelopeSetting::gate);
static_assert(CvEnvelope::velocity + detail::first_own_setting == EnvelopeSetting::gate_velocity);

constexpr double for_ever = std::numeric_limits<double>::infinity();

// Less than this much of a frame before its end, a stage is over: rounding.
constexpr double slack = 1.0e-6;

} // namespace

CvEnvelope::CvEnvelope(CvRange range) : ranges_{range, cv_unipolar, cv_unipolar, cv_unipolar} {}

std::vector<double> CvEnvelope::settings_of(const Envelope& envelope, double level_at,
                                            double bias_at)
{
    std::vector<double> all(inputs, 0.0);
    detail::put_settings(envelope, own_settings, all);
    all[velocity] = cv_gate_volts;
    all[level] = level_at;
    all[bias] = 0.5 * (bias_at + 1.0);
    return all;
}

CvPorts CvEnvelope::ports() const noexcept
{
    return {.inputs = ports_in, .outputs = ranges_};
}

double CvEnvelope::length(const Envelope& envelope, Stage stage) const noexcept EVENFLOW_REALTIME
{
    // One that is not in the mode is never reached.
    switch (stage) {
    case Stage::delay: return envelope.delay_s * sample_rate_;
    case Stage::attack: return envelope.attack_s * sample_rate_;
    case Stage::hold: return envelope.hold_s * sample_rate_;
    case Stage::decay: return envelope.decay_s * sample_rate_;
    case Stage::release: return envelope.release_s * sample_rate_;
    case Stage::idle:
    case Stage::sustain: break;
    }
    return for_ever;
}

CvEnvelope::Stage CvEnvelope::first(const Envelope& envelope) noexcept EVENFLOW_REALTIME
{
    return envelope.mode == EnvelopeMode::dahdsr ? Stage::delay : Stage::attack;
}

double CvEnvelope::round(const Envelope& envelope) const noexcept EVENFLOW_REALTIME
{
    const double up = length(envelope, Stage::attack);
    switch (envelope.mode) {
    case EnvelopeMode::ad:
    case EnvelopeMode::adsr: return up + length(envelope, Stage::decay);
    case EnvelopeMode::ar:
    case EnvelopeMode::asr: return up + length(envelope, Stage::release);
    case EnvelopeMode::dahdsr: break;
    }
    return length(envelope, Stage::delay) + up + length(envelope, Stage::hold)
           + length(envelope, Stage::decay);
}

CvEnvelope::Stage CvEnvelope::after(const Envelope& envelope, Stage stage, bool held) const
    noexcept EVENFLOW_REALTIME
{
    // A round that takes no time would never end: it waits instead.
    const bool again = envelope.loop && held && round(envelope) >= 1.0;
    const EnvelopeMode kind = envelope.mode;
    switch (stage) {
    case Stage::delay: return Stage::attack;
    case Stage::attack:
        switch (kind) {
        case EnvelopeMode::ar: return Stage::release;
        // At the top it would stand still, so in a loop it goes down at once.
        case EnvelopeMode::asr: return again ? Stage::release : Stage::sustain;
        case EnvelopeMode::dahdsr: return Stage::hold;
        case EnvelopeMode::ad:
        case EnvelopeMode::adsr: break;
        }
        return Stage::decay;
    case Stage::hold: return Stage::decay;
    case Stage::decay:
        if (again) {
            return first(envelope);
        }
        return kind == EnvelopeMode::ad ? Stage::idle : Stage::sustain;
    case Stage::release:
        return again && (kind == EnvelopeMode::ar || kind == EnvelopeMode::asr) ? first(envelope)
                                                                              : Stage::idle;
    case Stage::idle:
    case Stage::sustain: break;
    }
    return stage;
}

double CvEnvelope::end_of(const Envelope& envelope, Stage stage) const noexcept EVENFLOW_REALTIME
{
    switch (stage) {
    case Stage::attack:
    case Stage::hold: return peak_;
    case Stage::decay: return envelope.mode == EnvelopeMode::ad ? 0.0 : envelope.sustain * peak_;
    case Stage::sustain:
        return envelope.mode == EnvelopeMode::asr ? peak_ : envelope.sustain * peak_;
    case Stage::release:
    case Stage::idle: return 0.0;
    case Stage::delay: break;
    }
    return from_;
}

double CvEnvelope::at(const Envelope& envelope, double frames) const noexcept EVENFLOW_REALTIME
{
    const double whole = length(envelope, stage_);
    const double done =
        whole > 0.0 && whole < for_ever ? std::clamp(frames / whole, 0.0, 1.0) : 0.0;
    switch (stage_) {
    case Stage::delay: return from_;
    case Stage::attack: return from_ + (peak_ - from_) * bent(done, envelope.attack_curve);
    case Stage::hold: return peak_;
    case Stage::decay:
        return from_ + (end_of(envelope, stage_) - from_) * bent(done, envelope.decay_curve);
    case Stage::sustain: return end_of(envelope, stage_);
    case Stage::release: return from_ * (1.0 - bent(done, envelope.release_curve));
    case Stage::idle: break;
    }
    return 0.0;
}

void CvEnvelope::go_to(Stage stage) noexcept EVENFLOW_REALTIME
{
    stage_ = stage;
    into_ = 0.0;
}

void CvEnvelope::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const Envelope& envelope = detail::settings_from(stretch, own_settings, settings_);
    into_ += static_cast<double>(stretch.elapsed());
    ended_.go_on(stretch);
    const CvReading held = stretch.in(gate);
    // Past the end of its stage it goes on into the next by as much: one that takes no time is
    // passed over.
    const auto pass_stages = [&]() noexcept EVENFLOW_REALTIME {
        for (double whole = length(envelope, stage_); into_ >= whole - slack;
             whole = length(envelope, stage_)) {
            into_ = std::max(0.0, into_ - whole);
            from_ = end_of(envelope, stage_);
            const Stage next = after(envelope, stage_, held.on);
            if (next == Stage::idle || (stage_ >= Stage::decay && next == first(envelope))) {
                ended_.strike_within(round(envelope));
            }
            stage_ = next;
        }
    };
    pass_stages();

    if (held.fell && envelope.legato && stretch.length() == 0) {
        struck_ = true;
    } else if (held.fell && envelope.mode != EnvelopeMode::ad && stage_ != Stage::idle
               && stage_ != Stage::release) {
        from_ = at(envelope, into_);
        go_to(Stage::release);
    }
    if (held.rose && !struck_) {
        const double hard = std::clamp(stretch.in(velocity).from / cv_gate_volts, 0.0, 1.0);
        const double now = at(envelope, into_);
        peak_ = 1.0 - envelope.velocity * (1.0 - hard);
        from_ = envelope.from_zero ? 0.0 : now;
        go_to(first(envelope));
    }
    if (held.rose) {
        struck_ = false;
    }
    pass_stages();

    // To the last frame before the stage ends, and from there over that to the next.
    const double left = length(envelope, stage_) - into_;
    if (left < static_cast<double>(stretch.length())) {
        stretch.cut(std::max<std::int64_t>(
            1, static_cast<std::int64_t>(std::floor(left + slack))));
    }
    stretch.out(SlopeOutput::end, ended_.volts(stretch));
    const Envelope& end = detail::settings_to(stretch, own_settings, settings_);
    const double from = at(envelope, into_);
    const double to = at(end, into_ + static_cast<double>(stretch.length()));
    put_slopes(stretch, SlopeOutput::rise, SlopeOutput::fall, from, to);
    const CvReading by = stretch.in(level);
    const CvReading shift = stretch.in(bias);
    const CvRange& range = ranges_.front();
    stretch.out(SlopeOutput::value,
                cv_levelled(from, by.from, shift.from, range, CvMakes::one_way),
                cv_levelled(to, by.to, shift.to, range, CvMakes::one_way));
    if ((stage_ == Stage::idle || stage_ == Stage::sustain) && !ended_.on()) {
        stretch.rest();
    }
}

void CvEnvelope::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvEnvelope&>(previous);
    stage_ = was.stage_;
    into_ = was.into_;
    from_ = was.from_;
    peak_ = was.peak_;
    struck_ = was.struck_;
    ended_.take_over_from(was.ended_);
}

} // namespace evenflow::engine
