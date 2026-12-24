// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_attenuverter.hpp>

#include "setting_limits.hpp"

#include <stdexcept>

namespace evenflow::engine {

void check_settings(const Attenuverter& attenuverter)
{
    detail::check_for_project(attenuverter);
}

CvAttenuverter::CvAttenuverter(std::size_t channels, CvRange range)
    : channels_(channels), out_(channels + 1, range)
{
    if (channels < 1 || channels > Attenuverter::max_channels) {
        throw std::invalid_argument("an Attenuverter has 1 to 8 channels");
    }
    for (std::size_t n = 0; n < channels; ++n) {
        in_.push_back({.kind = CvInputKind::voltage});
        in_.push_back({.kind = CvInputKind::control});
        in_.push_back({.kind = CvInputKind::control});
    }
}

std::vector<double> CvAttenuverter::settings_of(const Attenuverter& settings)
{
    std::vector<double> all;
    for (const Attenuverter::Channel& channel : settings.channels) {
        all.push_back(channel.input);
        all.push_back(0.5 * (channel.level + 1.0));
        all.push_back(0.5 * (channel.offset / Attenuverter::max_volts + 1.0));
    }
    return all;
}

CvPorts CvAttenuverter::ports() const noexcept
{
    return {.inputs = in_, .outputs = out_};
}

void CvAttenuverter::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    bool straight = true;
    for (std::size_t n = 0; n < channels_; ++n) {
        // Of two that move the product bends.
        straight = straight && stretch.stands(input(n, level));
    }
    if (straight) {
        stretch.lengthen();
    }
    CvReading sum;
    for (std::size_t n = 0; n < channels_; ++n) {
        const CvReading in = stretch.in(input(n, signal));
        const CvReading by = stretch.in(input(n, level));
        const CvReading up = stretch.in(input(n, offset));
        const auto put = [](double volts, double at, double raised) noexcept EVENFLOW_REALTIME {
            return volts * (2.0 * at - 1.0) + Attenuverter::max_volts * (2.0 * raised - 1.0);
        };
        const double from = put(in.from, by.from, up.from);
        const double to = put(in.to, by.to, up.to);
        stretch.out(output(n), from, to);
        sum.from += from;
        sum.to += to;
    }
    stretch.out(mix, sum.from, sum.to);
    stretch.rest();
}

} // namespace evenflow::engine
