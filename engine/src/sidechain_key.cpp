// SPDX-License-Identifier: AGPL-3.0-or-later

#include "sidechain_key.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

constexpr double fade_seconds = 0.01; // FX-2
constexpr double butterworth_k = std::numbers::sqrt2; // 1 / Q
constexpr double quiet = 1.0e-9; // what is left in a cut that still rings

} // namespace

SidechainKey::SidechainKey(double sample_rate, Settings settings) noexcept
    : sample_rate_(std::max(sample_rate, 1.0)),
      fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate_ * fade_seconds)))),
      settings_(settings)
{
}

std::array<double, 2> SidechainKey::at(BuiltInEffect::Settings settings, std::size_t n,
                                       double own_left, double own_right) noexcept
    EVENFLOW_REALTIME
{
    std::array<double, 2> frame{own_left, own_right};
    if (from_source_) {
        const double mix = std::clamp(settings[settings_.mix].at(n) * 0.01, 0.0, 1.0);
        frame[0] = own_left + mix * (left_[n] - own_left);
        frame[1] = own_right + mix * (right_[n] - own_right);
    }
    if (settings_.low_cut) {
        cut(low_cut_, *settings_.low_cut, settings, n, true, frame);
    }
    if (settings_.high_cut) {
        cut(high_cut_, *settings_.high_cut, settings, n, false, frame);
    }
    if (left_ != nullptr) {
        left_[n] = frame[0];
        right_[n] = frame[1];
    }
    return frame;
}

void SidechainKey::cut(Filter& filter, const Settings::Cut& where,
                       BuiltInEffect::Settings settings, std::size_t n, bool high_pass,
                       std::array<double, 2>& frame) noexcept EVENFLOW_REALTIME
{
    filter.on.set_target(settings[where.on].at(n) >= 0.5 ? 1.0 : 0.0, fade_frames_);
    const double share = filter.on.next();
    if (share == 0.0 && filter.on.settled()) {
        // Off: it starts again from silence when it is switched on.
        filter.ic1 = {};
        filter.ic2 = {};
        return;
    }
    const double frequency = settings[where.frequency].at(n);
    if (frequency != filter.frequency || filter.g < 0.0) {
        filter.frequency = frequency;
        const double clamped = std::clamp(frequency, 1.0, 0.49 * sample_rate_);
        filter.g = std::tan(std::numbers::pi * clamped / sample_rate_);
    }
    const double g = filter.g;
    const double a1 = 1.0 / (1.0 + g * (g + butterworth_k));
    const double a2 = g * a1;
    const double a3 = g * a2;
    for (std::size_t side = 0; side < 2; ++side) {
        const double in = frame[side];
        const double v3 = in - filter.ic2[side];
        const double v1 = a1 * filter.ic1[side] + a2 * v3;
        const double v2 = filter.ic2[side] + a2 * filter.ic1[side] + a3 * v3;
        filter.ic1[side] = 2.0 * v1 - filter.ic1[side];
        filter.ic2[side] = 2.0 * v2 - filter.ic2[side];
        const double out = high_pass ? in - butterworth_k * v1 - v2 : v2;
        frame[side] = in + share * (out - in);
    }
}

void SidechainKey::skip(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    // The cuts would ring down over silence; what is left of them is let go.
    for (Filter* const filter : {&low_cut_, &high_cut_}) {
        filter->on.advance(frames);
        filter->ic1 = {};
        filter->ic2 = {};
    }
    if (left_ != nullptr) {
        std::fill_n(left_, frames, 0.0);
        std::fill_n(right_, frames, 0.0);
    }
}

bool SidechainKey::rings() const noexcept EVENFLOW_REALTIME
{
    const auto rings = [](const Filter& filter) noexcept EVENFLOW_REALTIME {
        return std::ranges::any_of(filter.ic1, [](double v) { return std::abs(v) > quiet; })
               || std::ranges::any_of(filter.ic2, [](double v) { return std::abs(v) > quiet; });
    };
    return rings(low_cut_) || rings(high_cut_);
}

void SidechainKey::reset() noexcept EVENFLOW_REALTIME
{
    for (Filter* const filter : {&low_cut_, &high_cut_}) {
        filter->ic1 = {};
        filter->ic2 = {};
    }
}

} // namespace evenflow::engine
