// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/chance.hpp>

#include <evenflow/engine/lfo.hpp>

#include "setting_limits.hpp"
#include "tool_settings.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <stdexcept>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, Chance::weights> own_settings{{
    detail::volts_input("gate", "Gate", Chance::max_volts),
    {.key = "balance", .name = "Balance", .initial = 0.5, .decimals = 2},
    {.key = "change_sides", .name = "Change Sides", .type = EffectSetting::Type::flag},
    {.key = "stay_on", .name = "Stay On", .type = EffectSetting::Type::flag},
}};
constexpr std::array<EffectSetting, 1> weight_setting{
    {{.key = "weight", .name = "Weight", .initial = 1.0, .decimals = 2}}};
constexpr auto weight_text = detail::numbered_text<Chance::max_outputs>(weight_setting);
constexpr auto chance_settings =
    detail::joined(own_settings, detail::numbered(weight_setting, weight_text));

class CvChance final : public detail::CvToolModule {
public:
    CvChance(const Chance& chance, std::uint64_t seed)
        : CvToolModule(chance, detail::all_gates), outputs_(chance.outputs.size()),
          seed_(detail::seed_for(seed, chance.sequence))
    {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        // From the start of the song it is the same each time.
        if (stretch.time().starts && started_ != stretch.frame()) {
            started_ = stretch.frame();
            drawn_ = 0;
            last_ = 0;
            on_.reset();
        }
        const CvReading gate = stretch.in(Chance::gates);
        if (gate.rose) {
            if (const std::optional<std::size_t> which = draw(stretch)) {
                const bool goes_on = value(stretch, Chance::changes).first >= 0.5;
                last_ = goes_on ? (last_ + *which) % outputs_ : *which;
                on_ = last_;
            } else if (value(stretch, Chance::stays).first < 0.5) {
                on_.reset();
            }
        }
        const bool any = gate.on || value(stretch, Chance::stays).first >= 0.5;
        for (std::size_t n = 0; n < outputs_; ++n) {
            stretch.out(n, any && on_ == n ? cv_gate_volts : 0.0);
        }
        stretch.rest();
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvChance&>(previous);
        drawn_ = was.drawn_;
        started_ = was.started_;
        last_ = was.last_ < outputs_ ? was.last_ : 0;
        on_ = was.on_ && *was.on_ < outputs_ ? was.on_ : std::nullopt;
    }

private:
    // One of the outputs, or none if no weight is more than 0.
    [[nodiscard]] std::optional<std::size_t> draw(const CvStretch& stretch) noexcept
        EVENFLOW_REALTIME
    {
        std::array<double, Chance::max_outputs> weight{};
        double all = 0.0;
        for (std::size_t n = 0; n < outputs_; ++n) {
            if (outputs_ == 2) {
                const double balance = value(stretch, Chance::balanced).first;
                weight[n] = n == 0 ? 1.0 - balance : balance;
            } else {
                weight[n] = value(stretch, Chance::weights + n).first;
            }
            all += weight[n];
        }
        double left = 0.5 * (random_value(seed_, drawn_++) + 1.0) * all;
        std::optional<std::size_t> found;
        for (std::size_t n = 0; n < outputs_ && (!found || left >= 0.0); ++n) {
            if (weight[n] > 0.0) {
                found = n;
                left -= weight[n];
            }
        }
        return found;
    }

    std::size_t outputs_;
    std::uint64_t seed_;
    std::uint64_t drawn_ = 0;           // so many times since the start
    std::int64_t started_ = never;      // the frame of that
    std::size_t last_ = 0;              // drawn
    std::optional<std::size_t> on_{};   // while the gate is, or it stays on
};

} // namespace

void check_settings(const Chance& chance)
{
    detail::check_for_project(chance);
    if (chance.outputs.size() < Chance::min_outputs) {
        throw std::invalid_argument("Project: Chance has 2 to 8 outputs");
    }
}

std::span<const EffectSetting> Chance::settings() const noexcept
{
    return std::span<const EffectSetting>(chance_settings).first(weights + outputs.size());
}

std::string Chance::output_name(std::size_t output) const
{
    return "Out " + std::to_string(output + 1);
}

std::unique_ptr<CvModule> Chance::module(std::uint64_t seed) const
{
    return std::make_unique<CvChance>(*this, seed);
}

} // namespace evenflow::engine
