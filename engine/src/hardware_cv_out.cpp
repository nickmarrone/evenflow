// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/hardware_cv_out.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <array>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, HardwareCvOut::count> output_settings{{
    detail::volts_input("volts", "Volts", HardwareCvOut::max_volts),
}};

// The render graph takes it from here to the output.
class CvHardwareOut final : public detail::CvKindModule {
public:
    explicit CvHardwareOut(const HardwareCvOut& tool) : CvKindModule(tool) {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        stretch.lengthen();
        const CvReading in = stretch.in(HardwareCvOut::signal);
        stretch.out(0, in.from, in.to);
        stretch.rest();
    }
    void take_over_from(const CvModule&) noexcept EVENFLOW_REALTIME override {}
};

} // namespace

void check_settings(const HardwareCvOut& tool)
{
    detail::check_for_project(tool);
}

std::span<const EffectSetting> HardwareCvOut::settings() const noexcept
{
    return output_settings;
}

std::unique_ptr<CvModule> HardwareCvOut::module(const ModuleMaking& /*making*/) const
{
    return std::make_unique<CvHardwareOut>(*this);
}

} // namespace evenflow::engine
