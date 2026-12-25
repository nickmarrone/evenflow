// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/divider.hpp>

#include "setting_limits.hpp"
#include "tool_settings.hpp"

#include <array>
#include <bitset>
#include <cmath>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, Divider::outputs> gate_settings{
    {detail::volts_input("gate", "Gate", Divider::max_volts),
     detail::volts_input("reset", "Reset", Divider::max_volts)}};
constexpr std::array<EffectSetting, Divider::Output::count> output_settings{{
    {.key = "every",
     .name = "Every",
     .min = Divider::min_every,
     .max = Divider::max_every,
     .initial = Divider::min_every},
    {.key = "shift", .name = "Shift", .max = Divider::max_every - 1},
}};
constexpr auto output_text = detail::numbered_text<Divider::max_outputs>(output_settings);
constexpr auto divider_settings =
    detail::joined(gate_settings, detail::numbered(output_settings, output_text));

class CvDivider final : public detail::CvToolModule {
public:
    explicit CvDivider(const Divider& divider)
        : CvToolModule(divider, detail::all_gates), outputs_(divider.divisions.size())
    {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        // On one frame the reset comes first, so that the gate is the first one after it.
        if (stretch.in(Divider::restarts).rose) {
            counted_ = 0;
        }
        const CvReading gate = stretch.in(Divider::gates);
        if (gate.rose) {
            for (std::size_t n = 0; n < outputs_; ++n) {
                const std::size_t of = Divider::outputs + n * Divider::Output::count;
                const std::int64_t every =
                    std::llround(value(stretch, of + Divider::Output::nth).first);
                const std::int64_t shift =
                    std::llround(value(stretch, of + Divider::Output::later).first);
                passes_[n] = counted_ >= shift && (counted_ - shift) % every == 0;
            }
            ++counted_;
        }
        for (std::size_t n = 0; n < outputs_; ++n) {
            stretch.out(n, gate.on && passes_[n] ? cv_gate_volts : 0.0);
        }
        stretch.rest();
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvDivider&>(previous);
        counted_ = was.counted_;
        passes_ = was.passes_;
    }

private:
    std::size_t outputs_;
    std::int64_t counted_ = 0;                  // gates since the reset
    std::bitset<Divider::max_outputs> passes_{}; // the last one, by that output
};

} // namespace

void check_settings(const Divider& divider)
{
    detail::check_for_project(divider);
}

std::span<const EffectSetting> Divider::settings() const noexcept
{
    return std::span<const EffectSetting>(divider_settings)
        .first(outputs + divisions.size() * Output::count);
}

std::string Divider::output_name(std::size_t output) const
{
    return "Out " + std::to_string(output + 1);
}

std::unique_ptr<CvModule> Divider::module(std::uint64_t /*seed*/) const
{
    return std::make_unique<CvDivider>(*this);
}

} // namespace evenflow::engine
