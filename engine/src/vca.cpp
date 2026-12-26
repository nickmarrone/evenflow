// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/vca.hpp>

#include "cv_channel_mix.hpp"
#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <array>
#include <cmath>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, vca_response_words.size()> response_choices{{
    {.word = "linear", .name = "Linear"},
    {.word = "exponential", .name = "Exponential"},
    {.word = "logarithmic", .name = "Logarithmic"},
}};

constexpr std::array<EffectSetting, Vca::Channel::count> channel_settings{{
    detail::volts_input("input", "Input", Vca::max_volts),
    {.key = "level", .name = "Level", .decimals = 2, .share = true},
    {.key = "response",
     .name = "Response",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(response_choices.size() - 1),
     .choices = response_choices},
}};
constexpr auto text = detail::numbered_text<Vca::max_channels>(channel_settings);
constexpr auto all_settings = detail::numbered(channel_settings, text);

double evenly_in_decibels(double level) noexcept EVENFLOW_REALTIME
{
    return level > 0.0 ? std::pow(10.0, Vca::range_db / 20.0 * (level - 1.0)) : 0.0;
}

double let_through(double level, double response) noexcept EVENFLOW_REALTIME
{
    if (level <= 0.0 || level >= 1.0) {
        return level <= 0.0 ? 0.0 : 1.0;
    }
    switch (static_cast<VcaResponse>(response)) {
    case VcaResponse::exponential: return evenly_in_decibels(level);
    case VcaResponse::logarithmic: return 1.0 - evenly_in_decibels(1.0 - level);
    case VcaResponse::linear: break;
    }
    return level;
}

class CvVca final : public detail::CvChannelMix {
public:
    explicit CvVca(const Vca& vca) : CvChannelMix(vca, {.each = Vca::Channel::count}) {}

private:
    [[nodiscard]] std::pair<double, double>
    gain(const CvStretch& stretch, std::size_t input) const noexcept EVENFLOW_REALTIME override
    {
        const auto level = value(stretch, input + Vca::Channel::opened);
        const double response = value(stretch, input + Vca::Channel::curve).first;
        const double from = let_through(level.first, response);
        return {from, level.second == level.first ? from : let_through(level.second, response)};
    }
};

} // namespace

void check_settings(const Vca& vca)
{
    detail::check_for_project(vca);
}

std::span<const EffectSetting> Vca::settings() const noexcept
{
    return std::span<const EffectSetting>(all_settings).first(channels.size() * Channel::count);
}

std::string Vca::output_name(std::size_t output) const
{
    return output == mix ? "Mix" : "Out " + std::to_string(output);
}

std::unique_ptr<CvModule> Vca::module(const ModuleMaking& /*making*/) const
{
    return std::make_unique<CvVca>(*this);
}

} // namespace evenflow::engine
