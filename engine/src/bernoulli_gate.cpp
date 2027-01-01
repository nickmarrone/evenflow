// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/bernoulli_gate.hpp>

#include <evenflow/engine/lfo.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <array>
#include <optional>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, BernoulliGate::count> all_settings{{
    detail::gate_input("gate", "Gate", BernoulliGate::max_volts),
    {.key = "balance", .name = "Balance", .initial = 0.5, .decimals = 2, .share = true},
    {.key = "change_sides", .name = "Change Sides", .type = EffectSetting::Type::flag},
    {.key = "stay_on", .name = "Stay On", .type = EffectSetting::Type::flag},
}};

class CvBernoulliGate final : public detail::CvKindModule {
public:
    CvBernoulliGate(const BernoulliGate& bernoulli, std::uint64_t seed)
        : CvKindModule(bernoulli, detail::all_gates),
          seed_(detail::seed_for(seed, bernoulli.sequence))
    {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        // From the start of the song it is the same each time.
        if (stretch.time().starts && started_ != stretch.frame()) {
            started_ = stretch.frame();
            drawn_ = 0;
            last_ = BernoulliGate::heads;
            on_.reset();
        }
        const CvReading gate = stretch.in(BernoulliGate::gates);
        if (gate.rose) {
            const double balance = value(stretch, BernoulliGate::balanced).first;
            const double drawn = 0.5 * (random_value(seed_, drawn_++) + 1.0);
            const bool second = drawn < balance || balance >= 1.0;
            const bool changes = value(stretch, BernoulliGate::changes).first >= 0.5;
            const bool from_second = changes && last_ == BernoulliGate::tails;
            last_ = second != from_second ? BernoulliGate::tails : BernoulliGate::heads;
            on_ = last_;
        }
        const bool any = gate.on || value(stretch, BernoulliGate::stays).first >= 0.5;
        for (std::size_t n = 0; n < BernoulliGate::outputs; ++n) {
            stretch.out(n, any && on_ == n ? cv_gate_volts : 0.0);
        }
        stretch.rest();
    }
    [[nodiscard]] bool begins_anew() noexcept EVENFLOW_REALTIME override
    {
        last_ = BernoulliGate::heads;
        on_.reset();
        return true;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvBernoulliGate&>(previous);
        drawn_ = was.drawn_;
        started_ = was.started_;
        last_ = was.last_;
        on_ = was.on_;
    }

private:
    std::uint64_t seed_;
    std::uint64_t drawn_ = 0;      // so many times since the start
    std::int64_t started_ = never; // the frame of that
    std::size_t last_ = BernoulliGate::heads;
    std::optional<std::size_t> on_{}; // while the gate is, or it stays on
};

} // namespace

void check_settings(const BernoulliGate& bernoulli)
{
    detail::check_for_project(bernoulli);
}

std::span<const EffectSetting> BernoulliGate::settings() const noexcept
{
    return all_settings;
}

std::string BernoulliGate::output_name(std::size_t output) const
{
    return output == heads ? "Heads" : "Tails";
}

std::unique_ptr<CvModule> BernoulliGate::module(const ModuleMaking& making) const
{
    return std::make_unique<CvBernoulliGate>(*this, making.seed);
}

} // namespace evenflow::engine
