// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/clip_modulation.hpp>

#include <evenflow/engine/cv_curves.hpp>

#include "kind_settings.hpp"

#include <array>
#include <memory>
#include <vector>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, 2> clip_modulation_settings{
    {detail::level_setting, detail::bias_setting}};

} // namespace

std::span<const EffectSetting> ClipModulation::settings() const noexcept EVENFLOW_REALTIME
{
    return clip_modulation_settings;
}

std::unique_ptr<CvModule> ClipModulation::module(const ModuleMaking& making) const
{
    return std::make_unique<CvClipModulation>(
        making.clips != nullptr ? *making.clips : std::vector<CurveOfClip>{}, making.range);
}

} // namespace evenflow::engine
