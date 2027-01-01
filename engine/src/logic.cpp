// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/logic.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, logic_output_words.size()> output_choices{{
    {.word = "gates", .name = "Gates"},
    {.word = "cv", .name = "CV"},
}};
constexpr std::array<EffectSetting, Logic::count> logic_settings{{
    detail::volts_input("a", "A", Logic::max_volts),
    detail::volts_input("b", "B", Logic::max_volts),
    {.key = "puts_out",
     .name = "Puts Out",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(output_choices.size() - 1),
     .choices = output_choices},
}};

constexpr std::array<EffectSetting, Compare::count> compare_settings{{
    detail::volts_input("a", "A", Compare::max_volts),
    detail::volts_input("b", "B", Compare::max_volts),
    {.key = "margin", .name = "Margin", .max = Compare::max_margin, .unit = "V", .decimals = 2},
}};

constexpr double gate(bool on) noexcept
{
    return on ? cv_gate_volts : 0.0;
}

class CvLogic final : public detail::CvKindModule {
public:
    explicit CvLogic(const Logic& logic) : CvKindModule(logic, detail::all_gates) {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        if (value(stretch, Logic::kind).first >= 0.5) {
            put_out_cv(stretch);
        } else {
            const bool a = stretch.in(Logic::one).on;
            const bool b = stretch.in(Logic::other).on;
            put(stretch, Logic::both, a && b);
            put(stretch, Logic::either, a || b);
            put(stretch, Logic::only_one, a != b);
        }
        stretch.rest();
    }

private:
    static constexpr std::size_t to_opposite = Logic::not_both - Logic::both;

    static void put(CvStretch& stretch, std::size_t output, bool on) noexcept EVENFLOW_REALTIME
    {
        stretch.out(output, gate(on));
        stretch.out(output + to_opposite, gate(!on));
    }
    static void put(CvStretch& stretch, std::size_t output, double from, double to) noexcept
        EVENFLOW_REALTIME
    {
        stretch.out(output, from, to);
        stretch.out(output + to_opposite, -from, -to);
    }
    static void put_out_cv(CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        // Which is the higher changes where they meet.
        const CvReading a = stretch.in(Logic::one);
        const CvReading b = stretch.in(Logic::other);
        stretch.cut(detail::frames_before_zero(a.from - b.from, a.to - b.to, stretch.length()));
        const double a_to = stretch.in(Logic::one).to;
        const double b_to = stretch.in(Logic::other).to;
        put(stretch, Logic::both, std::min(a.from, b.from), std::min(a_to, b_to));
        put(stretch, Logic::either, std::max(a.from, b.from), std::max(a_to, b_to));
        put(stretch, Logic::only_one, std::abs(a.from - b.from), std::abs(a_to - b_to));
    }
};

class CvCompare final : public detail::CvKindModule {
public:
    explicit CvCompare(const Compare& compare) : CvKindModule(compare) {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        stretch.lengthen();
        const auto first = value(stretch, Compare::one);
        const auto second = value(stretch, Compare::other);
        const auto margin = value(stretch, Compare::gap);
        const double from = first.first - second.first;
        const double to = first.second - second.second;
        on_ = on_ ? from > -margin.first : from > 0.0;
        // How far it is from where it changes over, which it does once that is 0.
        const double left = on_ ? from + margin.first : from;
        const double left_after = on_ ? to + margin.second : to;
        if (stretch.length() > 0) {
            if (!on_ && left == 0.0 && left_after > 0.0) {
                stretch.cut(1); // it goes above on the very next frame
            } else {
                stretch.cut(detail::frames_to_zero(left, left_after, stretch.length()));
            }
        }
        stretch.out(Compare::above, gate(on_));
        stretch.out(Compare::opposite, gate(!on_));
        stretch.rest();
    }
    [[nodiscard]] bool begins_anew() noexcept EVENFLOW_REALTIME override
    {
        on_ = false;
        return true;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        on_ = static_cast<const CvCompare&>(previous).on_;
    }

private:
    bool on_ = false;
};

} // namespace

void check_settings(const Logic& logic)
{
    detail::check_for_project(logic);
}

void check_settings(const Compare& compare)
{
    detail::check_for_project(compare);
}

std::span<const EffectSetting> Logic::settings() const noexcept
{
    return logic_settings;
}

std::string Logic::output_name(std::size_t output) const
{
    constexpr std::array<const char*, outputs> names{"And",     "Or",     "Xor",
                                                     "Not and", "Not or", "Not xor"};
    return output < names.size() ? names[output] : "";
}

std::unique_ptr<CvModule> Logic::module(const ModuleMaking& /*making*/) const
{
    return std::make_unique<CvLogic>(*this);
}

std::span<const EffectSetting> Compare::settings() const noexcept
{
    return compare_settings;
}

std::string Compare::output_name(std::size_t output) const
{
    constexpr std::array<const char*, outputs> names{"A above B", "Not above"};
    return output < names.size() ? names[output] : "";
}

std::unique_ptr<CvModule> Compare::module(const ModuleMaking& /*making*/) const
{
    return std::make_unique<CvCompare>(*this);
}

} // namespace evenflow::engine
