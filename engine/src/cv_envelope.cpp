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
    std::array<std::size_t, 3>{CvEnvelope::mode, CvEnvelope::from_zero, CvEnvelope::legato},
    std::array<std::size_t, 1>{CvEnvelope::gate},
    std::array<std::size_t, 1>{CvEnvelope::velocity});

constexpr std::size_t own_settings = CvEnvelope::legato + 1;
static_assert(own_settings + detail::first_own_setting == EnvelopeSetting::gate);
static_assert(CvEnvelope::velocity + detail::first_own_setting == EnvelopeSetting::gate_velocity);

constexpr double for_ever = std::numeric_limits<double>::infinity();

// Less than this much of a frame before its end, a stage is over: rounding.
constexpr double slack = 1.0e-6;

} // namespace

CvEnvelope::CvEnvelope(CvRange range) : range_(range) {}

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
    return {.inputs = ports_in, .outputs = {&range_, 1}};
}

double CvEnvelope::length(const Envelope& envelope, Stage stage) const noexcept EVENFLOW_REALTIME
{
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

CvEnvelope::Stage CvEnvelope::after(const Envelope& envelope, Stage stage) noexcept
    EVENFLOW_REALTIME
{
    switch (stage) {
    case Stage::delay: return Stage::attack;
    case Stage::attack: return Stage::hold;
    case Stage::hold: return Stage::decay;
    case Stage::decay:
        if (envelope.mode == EnvelopeMode::once) {
            return Stage::release;
        }
        // A round that takes no time would never end: it waits as Held does.
        return envelope.mode == EnvelopeMode::loop
                       && envelope.attack_s + envelope.hold_s + envelope.decay_s > 0.0
                   ? Stage::attack
                   : Stage::sustain;
    case Stage::release: return Stage::idle;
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
    case Stage::decay:
    case Stage::sustain: return envelope.sustain * peak_;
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
    // Past the end of its stage it goes on into the next by as much: one that takes no time is
    // passed over.
    const auto pass_stages = [&]() noexcept EVENFLOW_REALTIME {
        for (double whole = length(envelope, stage_); into_ >= whole - slack;
             whole = length(envelope, stage_)) {
            into_ = std::max(0.0, into_ - whole);
            from_ = end_of(envelope, stage_);
            stage_ = after(envelope, stage_);
        }
    };
    pass_stages();

    const CvReading held = stretch.in(gate);
    if (held.fell && envelope.legato && stretch.length() == 0) {
        struck_ = true;
    } else if (held.fell && envelope.mode != EnvelopeMode::once && stage_ != Stage::idle
               && stage_ != Stage::release) {
        from_ = at(envelope, into_);
        go_to(Stage::release);
    }
    if (held.rose && !struck_) {
        const double hard = std::clamp(stretch.in(velocity).from / cv_gate_volts, 0.0, 1.0);
        const double now = at(envelope, into_);
        peak_ = 1.0 - envelope.velocity * (1.0 - hard);
        from_ = envelope.from_zero ? 0.0 : now;
        go_to(Stage::delay);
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
    const Envelope& end = detail::settings_to(stretch, own_settings, settings_);
    const CvReading by = stretch.in(level);
    const CvReading shift = stretch.in(bias);
    stretch.out(0, cv_levelled(at(envelope, into_), by.from, shift.from, range_,
                            CvMakes::one_way),
                cv_levelled(at(end, into_ + static_cast<double>(stretch.length())), by.to,
                            shift.to, range_,
                            CvMakes::one_way));
    if (stage_ == Stage::idle || stage_ == Stage::sustain) {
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
}

} // namespace evenflow::engine
