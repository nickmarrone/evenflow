// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/logic.hpp>

#include "setting_limits.hpp"
#include "tool_settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, 1> logic_input{
    {detail::volts_input("input", "Input", Logic::max_volts)}};
constexpr auto logic_text = detail::numbered_text<Logic::max_inputs>(logic_input);
constexpr auto logic_settings = detail::numbered(logic_input, logic_text);

constexpr std::array<EffectSetting, Compare::count> compare_settings{{
    detail::volts_input("first", "First", Compare::max_volts),
    detail::volts_input("second", "Second", Compare::max_volts),
    {.key = "margin", .name = "Margin", .max = Compare::max_margin, .unit = "V", .decimals = 2},
}};

constexpr double gate(bool on) noexcept
{
    return on ? cv_gate_volts : 0.0;
}

class CvLogic final : public detail::CvToolModule {
public:
    explicit CvLogic(const Logic& logic)
        : CvToolModule(logic, detail::all_gates), inputs_(logic.inputs.size())
    {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        std::size_t on = 0;
        for (std::size_t n = 0; n < inputs_; ++n) {
            on += stretch.in(n).on ? 1U : 0U;
        }
        stretch.out(Logic::all, gate(on == inputs_));
        stretch.out(Logic::any, gate(on > 0));
        stretch.out(Logic::odd, gate(on % 2 == 1));
        stretch.out(Logic::not_all, gate(on != inputs_));
        stretch.out(Logic::none, gate(on == 0));
        stretch.out(Logic::even, gate(on % 2 == 0));

        // Which is the highest changes where two meet.
        std::int64_t meet = stretch.length();
        for (std::size_t a = 0; a < inputs_ && meet > 0; ++a) {
            for (std::size_t b = a + 1; b < inputs_; ++b) {
                const CvReading one = stretch.in(a);
                const CvReading other = stretch.in(b);
                meet = std::min(meet, detail::frames_before_zero(one.from - other.from,
                                                                 one.to - other.to,
                                                                 stretch.length()));
            }
        }
        stretch.cut(meet);
        CvReading higher = stretch.in(0);
        CvReading lower = higher;
        for (std::size_t n = 1; n < inputs_; ++n) {
            const CvReading in = stretch.in(n);
            higher.from = std::max(higher.from, in.from);
            higher.to = std::max(higher.to, in.to);
            lower.from = std::min(lower.from, in.from);
            lower.to = std::min(lower.to, in.to);
        }
        stretch.out(Logic::higher, higher.from, higher.to);
        stretch.out(Logic::lower, lower.from, lower.to);
        stretch.rest();
    }

private:
    std::size_t inputs_;
};

class CvCompare final : public detail::CvToolModule {
public:
    explicit CvCompare(const Compare& compare) : CvToolModule(compare) {}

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
    if (logic.inputs.size() < Logic::min_inputs) {
        throw std::invalid_argument("Project: Logic has 2 to 4 inputs");
    }
}

void check_settings(const Compare& compare)
{
    detail::check_for_project(compare);
}

std::span<const EffectSetting> Logic::settings() const noexcept
{
    return std::span<const EffectSetting>(logic_settings).first(inputs.size());
}

std::string Logic::output_name(std::size_t output) const
{
    constexpr std::array<const char*, outputs> names{"And",  "Or",   "Xor",    "Nand",
                                                     "Nor",  "Xnor", "Higher", "Lower"};
    return output < names.size() ? names[output] : "";
}

std::unique_ptr<CvModule> Logic::module(std::uint64_t /*seed*/) const
{
    return std::make_unique<CvLogic>(*this);
}

std::span<const EffectSetting> Compare::settings() const noexcept
{
    return compare_settings;
}

std::string Compare::output_name(std::size_t output) const
{
    constexpr std::array<const char*, outputs> names{"Gate", "Opposite"};
    return output < names.size() ? names[output] : "";
}

std::unique_ptr<CvModule> Compare::module(std::uint64_t /*seed*/) const
{
    return std::make_unique<CvCompare>(*this);
}

} // namespace evenflow::engine
