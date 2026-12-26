// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/rectifier.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, Rectifier::count> rectifier_settings{
    {detail::volts_input("input", "Input", Rectifier::max_volts),
     detail::volts_input("zero", "Zero", Rectifier::max_volts)}};

class CvRectifier final : public detail::CvKindModule {
public:
    explicit CvRectifier(const Rectifier& rectifier) : CvKindModule(rectifier) {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        stretch.lengthen();
        const auto above = [&]() noexcept EVENFLOW_REALTIME {
            const CvReading in = stretch.in(Rectifier::signal);
            const CvReading zero = stretch.in(Rectifier::line);
            return std::pair{in.from - zero.from, in.to - zero.to};
        };
        // It bends where it goes through the line.
        const auto [before, after] = above();
        if (stretch.length() > 0) {
            stretch.cut(detail::frames_before_zero(before, after, stretch.length()));
        }
        const auto [from, to] = above();
        stretch.out(Rectifier::positive, std::max(from, 0.0), std::max(to, 0.0));
        stretch.out(Rectifier::negative, std::max(-from, 0.0), std::max(-to, 0.0));
        stretch.out(Rectifier::full, std::abs(from), std::abs(to));
        stretch.rest();
    }
};

} // namespace

void check_settings(const Rectifier& rectifier)
{
    detail::check_for_project(rectifier);
}

std::span<const EffectSetting> Rectifier::settings() const noexcept
{
    return rectifier_settings;
}

std::string Rectifier::output_name(std::size_t output) const
{
    constexpr std::array<const char*, outputs> names{"Positive", "Negative", "Full"};
    return output < names.size() ? names[output] : "";
}

std::unique_ptr<CvModule> Rectifier::module(const ModuleMaking& /*making*/) const
{
    return std::make_unique<CvRectifier>(*this);
}

} // namespace evenflow::engine
