// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/slew.hpp>

#include "setting_limits.hpp"
#include "tool_settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::engine {
namespace {

constexpr double quarter = 13.0; // its place in the lengths

constexpr std::array<EffectSetting, Slew::count> slew_settings{{
    detail::volts_input("input", "Input", Slew::max_volts),
    detail::time_setting("rise_s", "Rise", Slew::max_seconds, 0.1),
    detail::time_setting("fall_s", "Fall", Slew::max_seconds, 0.1),
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag},
    detail::cycle_setting("rise_length", "Rise Length", quarter),
    detail::cycle_setting("fall_length", "Fall Length", quarter),
    detail::bend_setting("rise_curve", "Rise Curve"),
    detail::bend_setting("fall_curve", "Fall Curve"),
}};

constexpr double slack = 1.0e-9; // rounding, in volts

class CvSlew final : public detail::CvToolModule {
public:
    explicit CvSlew(const Slew& slew) : CvToolModule(slew) {}

    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        sample_rate_ = sample_rate;
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        const CvReading in = stretch.in(Slew::signal);
        const double now = known_ ? stretch.last(0) : in.from;
        known_ = true;
        into_ += static_cast<double>(stretch.elapsed());
        const double away = in.from - now;
        if (std::abs(away) <= slack) {
            follow(stretch, now);
            return;
        }
        // Another way starts where the input turns to the other side, or jumps: then it goes
        // on from where it is.
        const bool up = away > 0.0;
        if (!moves_ || up != up_ || std::abs(in.from - stretched_to(stretch)) > slack) {
            start(now, up);
        }
        move(stretch);
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvSlew&>(previous);
        known_ = was.known_;
        moves_ = was.moves_;
        up_ = was.up_;
        began_ = was.began_;
        into_ = was.into_;
        volt_ = was.volt_;
        input_ = was.input_;
        slope_ = was.slope_;
    }

private:
    void start(double at, bool up) noexcept EVENFLOW_REALTIME
    {
        moves_ = true;
        up_ = up;
        began_ = at;
        into_ = 0.0;
    }
    // Where the input would be if it had only gone on.
    [[nodiscard]] double stretched_to(const CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        return input_ + slope_ * static_cast<double>(stretch.elapsed());
    }
    void remember(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        const CvReading in = stretch.in(Slew::signal);
        input_ = in.from;
        slope_ = stretch.length() > 0
                     ? (in.to - in.from) / static_cast<double>(stretch.length())
                     : 0.0;
    }
    // How many frames a volt takes, either way.
    [[nodiscard]] double frames_a_volt(const CvStretch& stretch, bool up) const noexcept
        EVENFLOW_REALTIME
    {
        double frames = value(stretch, up ? Slew::rise : Slew::fall).first * sample_rate_;
        if (value(stretch, Slew::sync).first >= 0.5) {
            const auto length = static_cast<std::size_t>(
                std::lround(value(stretch, up ? Slew::rise_note : Slew::fall_note).first));
            const double pace = stretch.time().ticks_per_frame;
            frames = pace > 0.0 ? static_cast<double>(lfo_cycle_words[length].value.ticks(
                                      stretch.time().ticks_per_bar))
                                      / pace
                                : 0.0;
        }
        return frames / 10.0;
    }

    // It is where the input is, and stays with it while that is slow enough.
    void follow(CvStretch& stretch, double now) noexcept EVENFLOW_REALTIME
    {
        moves_ = false;
        stretch.lengthen();
        const CvReading in = stretch.in(Slew::signal);
        const double way = in.to - in.from;
        const double frames = static_cast<double>(stretch.length());
        if (std::abs(way) * frames_a_volt(stretch, way > 0.0) <= frames * (1.0 + slack)) {
            remember(stretch);
            stretch.out(0, in.from, in.to);
            stretch.rest();
            return;
        }
        start(now, way > 0.0);
        move(stretch);
    }

    void move(CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        const double volt = frames_a_volt(stretch, up_);
        if (volt != volt_) { // it may go faster or slower from here on
            volt_ = volt;
            start(stretch.last(0), up_);
        }
        const double curve = value(stretch, up_ ? Slew::rise_bend : Slew::fall_bend).first;
        CvReading in = stretch.in(Slew::signal);
        const double side = up_ ? 1.0 : -1.0;
        if (volt > 0.0 && stretch.length() > 0) {
            if (curve == 0.0 && stretch.stands(up_ ? Slew::rise : Slew::fall)
                && stretch.stands(Slew::sync)) {
                stretch.lengthen();
                in = stretch.in(Slew::signal);
            }
            // It arrives once it has been on the way for as long as the whole way takes, which
            // grows or shrinks as the input moves on.
            const double slope = (in.to - in.from) / static_cast<double>(stretch.length());
            const double gains = 1.0 - volt * side * slope;
            const double left = (volt * side * (in.from - began_) - into_) / gains;
            if (gains > 0.0 && left < static_cast<double>(stretch.length())) {
                stretch.cut(std::max<std::int64_t>(
                    1, static_cast<std::int64_t>(std::ceil(left - 1.0e-6))));
                in = stretch.in(Slew::signal);
            }
        }
        remember(stretch);
        const auto at = [&](double input, double into) noexcept EVENFLOW_REALTIME {
            const double whole = volt * std::abs(input - began_);
            return into >= whole - 1.0e-6 ? input
                                          : began_ + (input - began_) * bent(into / whole, curve);
        };
        stretch.out(0, volt > 0.0 ? stretch.last(0) : in.from,
                    at(in.to, into_ + static_cast<double>(stretch.length())));
    }

    double sample_rate_ = 48000.0;
    bool known_ = false; // it has begun, where the input was
    bool moves_ = false; // it is on its way
    bool up_ = false;
    double began_ = 0.0; // from there
    double into_ = 0.0;  // so many frames ago
    double volt_ = 0.0;  // the frames that each took
    double input_ = 0.0; // where the last stretch began, and by how much a frame it moved
    double slope_ = 0.0;
};

} // namespace

void check_settings(const Slew& slew)
{
    detail::check_for_project(slew);
}

std::span<const EffectSetting> Slew::settings() const noexcept
{
    return slew_settings;
}

std::unique_ptr<CvModule> Slew::module(std::uint64_t /*seed*/) const
{
    return std::make_unique<CvSlew>(*this);
}

} // namespace evenflow::engine
