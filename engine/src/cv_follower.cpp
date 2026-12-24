// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_follower.hpp>

#include <evenflow/engine/cv_level.hpp>

#include "cv_settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::engine {

namespace {

constexpr auto ports_in = detail::cv_ports<CvFollower::inputs>(
    std::array<std::size_t, 6>{CvFollower::low_cut, CvFollower::high_cut, CvFollower::detect,
                               CvFollower::scale, CvFollower::delay_synced,
                               CvFollower::delay_note},
    std::array<std::size_t, 0>{});

constexpr std::size_t own_settings = CvFollower::delay_note + 1;
static_assert(own_settings + detail::first_own_setting == FollowerSetting::count);

} // namespace

CvFollower::CvFollower(CvRange range) : range_(range), player_({}, sample_rate_) {}

std::vector<double> CvFollower::settings_of(const Follower& follower, double level_at,
                                            double bias_at)
{
    std::vector<double> all(inputs, 0.0);
    detail::put_settings(follower, own_settings, all);
    all[level] = level_at;
    all[bias] = 0.5 * (bias_at + 1.0);
    return all;
}

CvPorts CvFollower::ports() const noexcept
{
    return {.inputs = ports_in, .outputs = {&range_, 1}};
}

void CvFollower::prepare(double sample_rate, std::size_t max_frames)
{
    sample_rate_ = sample_rate;
    player_ = FollowerPlayer({}, sample_rate);
    // What a block leaves is less than a point.
    sound_.assign(max_frames + static_cast<std::size_t>(cv_point_frames), {});
    outputs_.assign(static_cast<std::size_t>(std::ceil(Follower::max_delay_s * sample_rate
                                                       / static_cast<double>(cv_point_frames)))
                        + 2,
                    0.0F);
}

void CvFollower::hear(const double* left, const double* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    frames = std::min(frames, sound_.size() - waiting_);
    std::size_t at = (next_sound_ + waiting_) % sound_.size();
    for (std::size_t n = 0; n < frames; ++n) {
        sound_[at] = {left != nullptr ? left[n] : 0.0, right != nullptr ? right[n] : 0.0};
        at = at + 1 == sound_.size() ? 0 : at + 1;
    }
    waiting_ += frames;
}

void CvFollower::measure(std::int64_t frames) noexcept EVENFLOW_REALTIME
{
    for (std::int64_t n = 0; n < frames; ++n) {
        std::array<double, 2> heard{};
        if (waiting_ > 0) {
            heard = sound_[next_sound_];
            next_sound_ = next_sound_ + 1 == sound_.size() ? 0 : next_sound_ + 1;
            --waiting_;
        }
        const double output = player_.next(heard[0], heard[1]);
        ++measured_;
        if (measured_ % cv_point_frames == 0) {
            outputs_[static_cast<std::size_t>(measured_ / cv_point_frames) % outputs_.size()] =
                static_cast<float>(output);
        }
    }
}

double CvFollower::ago(double frames) const noexcept EVENFLOW_REALTIME
{
    // In a straight line between those that are kept, and from the last of them to now.
    const double at = static_cast<double>(measured_) - frames;
    if (at <= 0.0) {
        return 0.0;
    }
    const std::int64_t newest = measured_ / cv_point_frames;
    const auto kept = [&](std::int64_t n) noexcept EVENFLOW_REALTIME {
        return static_cast<double>(outputs_[static_cast<std::size_t>(n) % outputs_.size()]);
    };
    const auto before = static_cast<std::int64_t>(at / static_cast<double>(cv_point_frames));
    const double into = at - static_cast<double>(before * cv_point_frames);
    if (before < newest) {
        return std::lerp(kept(before), kept(before + 1),
                         into / static_cast<double>(cv_point_frames));
    }
    const std::int64_t since = measured_ - newest * cv_point_frames;
    return since == 0 ? kept(newest)
                      : std::lerp(kept(newest), player_.output(),
                                  into / static_cast<double>(since));
}

void CvFollower::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const Follower& follower = detail::settings_from(stretch, own_settings, settings_);
    if (follower != player_.follower()) {
        player_.change(follower);
    }
    measure(stretch.elapsed());

    const ModulationTime& time = stretch.time();
    const double synced =
        time.ticks_per_frame > 0.0
            ? static_cast<double>(follower.delay_note.ticks(time.ticks_per_bar))
                  / time.ticks_per_frame
            : 0.0;
    const double delayed = std::clamp(follower.delay_synced ? synced
                                                            : follower.delay_s * sample_rate_,
                                      0.0, Follower::max_delay_s * sample_rate_);
    // The line ends that much after what it goes to was measured, or as soon as it can.
    const double to = ago(std::max(0.0, delayed - static_cast<double>(stretch.length())));
    // From where the last line got to, which something may have cut short.
    const double from =
        length_ > 0 ? std::lerp(from_, to_,
                                static_cast<double>(std::min(stretch.elapsed(), length_))
                                    / static_cast<double>(length_))
                    : to_;
    const CvReading by = stretch.in(level);
    const CvReading shift = stretch.in(bias);
    stretch.out(0, cv_levelled(from, by.from, shift.from, range_,
                            CvMakes::one_way),
                cv_levelled(to, by.to, shift.to, range_,
                            CvMakes::one_way));
    from_ = from;
    to_ = to;
    length_ = stretch.length();
}

void CvFollower::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvFollower&>(previous);
    player_.take_over_from(was.player_);
    if (sound_.size() == was.sound_.size() && outputs_.size() == was.outputs_.size()) {
        std::ranges::copy(was.sound_, sound_.begin());
        std::ranges::copy(was.outputs_, outputs_.begin());
        next_sound_ = was.next_sound_;
        waiting_ = was.waiting_;
        measured_ = was.measured_;
    }
    from_ = was.from_;
    to_ = was.to_;
    length_ = was.length_;
}

} // namespace evenflow::engine
