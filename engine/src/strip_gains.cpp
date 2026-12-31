// SPDX-License-Identifier: AGPL-3.0-or-later

#include "strip_gains.hpp"

#include <algorithm>

namespace evenflow::engine {

namespace {

// Where what mute and solo let through is going, at a frame.
double let_through(const DestinationBlock& mute, std::size_t frame,
                   const StripGains::Hearing& hearing) noexcept EVENFLOW_REALTIME
{
    return hearing.let && mute.at(frame) < 0.5 ? 1.0 : 0.0;
}

} // namespace

void StripGains::follow(const DestinationValues& values, DestinationValues::Index volume,
                        DestinationValues::Index pan, DestinationValues::Index mute,
                        Pan pan_kind) noexcept
{
    pan_kind_ = pan_kind;
    values_ = &values;
    volume_ = volume;
    pan_ = pan;
    mute_ = mute;
}

void StripGains::Cross::aim(const Hearing& hearing, bool has_position) noexcept EVENFLOW_REALTIME
{
    const auto on = [&](CrossfadeSide side) noexcept EVENFLOW_REALTIME {
        return has_position && hearing.side == side ? 1.0 : 0.0;
    };
    on_a.set_target(on(CrossfadeSide::a), hearing.ramp_frames);
    on_b.set_target(on(CrossfadeSide::b), hearing.ramp_frames);
    if (!begun) {
        begun = true;
        curve = hearing.curve;
        turned.set_target(1.0, 0);
    }
    if (hearing.curve != curve) {
        former = curve;
        curve = hearing.curve;
        turned = {};
        turned.set_target(0.0, 0);
    }
    turned.set_target(1.0, hearing.ramp_frames);
    left.set_target(1.0, hearing.ramp_frames);
}

void StripGains::Cross::leave() noexcept EVENFLOW_REALTIME
{
    left = {};
    left.set_target(last, 0);
    for (GainRamp* const on : {&on_a, &on_b}) {
        *on = {};
        on->set_target(0.0, 0);
    }
}

void StripGains::Cross::advance(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (GainRamp* const ramp : {&on_a, &on_b, &turned, &left}) {
        ramp->advance(frames);
    }
}

double StripGains::Cross::next(double position) noexcept EVENFLOW_REALTIME
{
    CrossfadeGains gains = crossfade_gains(curve, position);
    const double now = turned.next();
    if (now != 1.0) {
        const CrossfadeGains before = crossfade_gains(former, position);
        gains.a = now * gains.a + (1.0 - now) * before.a;
        gains.b = now * gains.b + (1.0 - now) * before.b;
    }
    last = left.next() * (1.0 - on_a.next() * (1.0 - gains.a) - on_b.next() * (1.0 - gains.b));
    return last;
}

void StripGains::reserve_block(std::size_t frames)
{
    for (std::vector<double>* const gains : {&lefts_, &rights_, &audibles_}) {
        gains->resize(std::max(frames, gains->size()));
    }
}

void StripGains::skip(std::size_t frames, const Hearing& hearing) noexcept EVENFLOW_REALTIME
{
    state_ = State::silent;
    cross_.aim(hearing, position_.has_value());
    cross_.advance(frames);
    const DestinationBlock mute = values_->at(mute_);
    if (mute.steady) {
        audible_.set_target(let_through(mute, 0, hearing), hearing.ramp_frames);
        audible_.advance(frames);
        return;
    }
    for (std::size_t n = 0; n < frames; ++n) {
        audible_.set_target(let_through(mute, n, hearing), hearing.ramp_frames);
        (void)audible_.next();
    }
}

void StripGains::work_out(std::size_t frames, const Hearing& hearing) noexcept EVENFLOW_REALTIME
{
    const DestinationBlock volume = values_->at(volume_);
    const DestinationBlock pan = values_->at(pan_);
    const DestinationBlock mute = values_->at(mute_);
    cross_.aim(hearing, position_.has_value());
    audible_.set_target(let_through(mute, 0, hearing), hearing.ramp_frames);
    // Whether the mute, or a ramp after it, changes anything within the block.
    audible_moves_ = !audible_.settled() || !mute.steady;
    if (!audible_moves_ && audible_.value() == 0.0) {
        state_ = State::silent;
        cross_.advance(frames);
        return;
    }
    const bool crosses = !cross_.idle();
    const DestinationBlock position =
        position_ ? values_->at(*position_) : DestinationBlock{.value = 0.0};
    if (!crosses) {
        cross_.last = 1.0;
    }
    steady_.audible = audible_.value();
    if (!audible_moves_ && volume.steady && pan.steady
        && (!crosses || (position.steady && !cross_.moves()))) {
        state_ = State::steady;
        const PanGains sides = sides_of(pan.value);
        steady_.left = sides.left * volume.value;
        steady_.right = sides.right * volume.value;
        if (crosses) {
            const double by = cross_.next(position.value);
            steady_.left *= by;
            steady_.right *= by;
        }
        return;
    }

    // The volume's gain times the pan's, sample by sample while any of them moves
    // (MOD-13).
    state_ = State::moving;
    double* const lefts = lefts_.data();
    double* const rights = rights_.data();
    if (pan.steady) {
        const PanGains sides = sides_of(pan.value);
        std::fill_n(lefts, frames, sides.left);
        std::fill_n(rights, frames, sides.right);
    } else {
        const double* const positions = pan.values;
        const bool law = pan_kind_ == Pan::law;
        if (law) {
            // Several samples at a time, and then those at an end once more.
            for (std::size_t n = 0; n < frames; ++n) {
                const PanGains sides = detail::pan_gains_inside(positions[n]);
                lefts[n] = sides.left;
                rights[n] = sides.right;
            }
        }
        for (std::size_t n = 0; n < frames; ++n) {
            const double at = positions[n];
            if (!law || !(at > MixerStrip::min_pan && at < MixerStrip::max_pan)) {
                const PanGains sides = sides_of(at);
                lefts[n] = sides.left;
                rights[n] = sides.right;
            }
        }
    }
    const auto scale = [=](auto gain) noexcept EVENFLOW_REALTIME {
        for (std::size_t n = 0; n < frames; ++n) {
            const double by = gain(n);
            lefts[n] *= by;
            rights[n] *= by;
        }
    };
    if (volume.steady) {
        scale([&](std::size_t) noexcept EVENFLOW_REALTIME { return volume.value; });
    } else {
        scale([&](std::size_t n) noexcept EVENFLOW_REALTIME { return volume.values[n]; });
    }
    if (crosses) {
        scale([&](std::size_t n) noexcept EVENFLOW_REALTIME {
            return cross_.next(position.at(n));
        });
    }
    if (audible_moves_) {
        scale([&](std::size_t n) noexcept EVENFLOW_REALTIME {
            audible_.set_target(let_through(mute, n, hearing), hearing.ramp_frames);
            audibles_[n] = audible_.next();
            return audibles_[n];
        });
    }
}

} // namespace evenflow::engine
