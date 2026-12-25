// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a CV tool is to the rest: a kind of module (modulator.hpp) that says by itself what its
// settings and outputs are, and makes the CvModule that it runs as. All that every module does
// goes by that.
//
// The inputs of its module are its settings, one for one: those that its describe() lists
// (settings.hpp), in the same order as its table settings() has them. What it lists after those
// is saved with it but is no input.

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/effect_type.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

template <typename Kind>
concept CvTool = requires(const Kind& tool, std::size_t output) {
    // As many as it has now: with a channel more there are more.
    { tool.settings() } -> std::same_as<std::span<const EffectSetting>>;
    { tool.output_count() } -> std::same_as<std::size_t>;
    // Empty where there is only one.
    { tool.output_name(output) } -> std::same_as<std::string>;
    // Whether the usual range of an output is 0 to 10 V instead of -5 to +5 V (TOOL-43).
    { tool.one_way(output) } -> std::same_as<bool>;
};

// One that is a module by itself, and hears nothing but its inputs.
template <typename Kind>
concept MadeCvTool = CvTool<Kind> && requires(const Kind& tool, std::uint64_t seed) {
    // `seed` picks what is random in it (TOOL-7).
    { tool.module(seed) } -> std::same_as<std::unique_ptr<CvModule>>;
};

// One that a gate can start anew: started_by() is the setting where that comes in (TOOL-47).
template <typename Kind>
concept StartedCvTool = CvTool<Kind> && requires {
    { Kind::started_by() } -> std::same_as<std::size_t>;
};

// One with channels that go into its output Mix, but for those whose own output is patched
// (TOOL-9). After its settings its module has an input more for each channel, from 0 to 1: how far
// that is left out. Being an input, it moves over without a click when a cable comes or goes.
template <typename Kind>
concept MixingCvTool = CvTool<Kind> && requires(const Kind& tool, std::size_t channel) {
    tool.channels.size();
    { Kind::output(channel) } -> std::same_as<std::size_t>;
    { Kind::mix } -> std::convertible_to<std::size_t>;
};

namespace detail {

// "Settings" for a describe() that find the one at a place, as the number that modulation has
// for it, and set it to the nearest value it can have where there is one to set.
class SettingAt {
public:
    explicit constexpr SettingAt(std::size_t place, const double* to = nullptr) noexcept
        : left_(place), to_(to)
    {}
    [[nodiscard]] constexpr double value() const noexcept { return value_; }

    template <typename Number>
    constexpr void number(std::string_view, Number& value, double least, double most) noexcept
    {
        at(value, [&](double to) { return to > least ? std::min(to, most) : least; });
    }
    template <typename Whole>
    void whole(std::string_view, Whole& value, int least, int most) noexcept
    {
        at(value, [&](double to) {
            return static_cast<std::remove_const_t<Whole>>(
                to > least ? std::min(std::round(to), static_cast<double>(most)) : least);
        });
    }
    template <typename Flag>
    constexpr void flag(std::string_view, Flag& value, bool) noexcept
    {
        at(value, [](double to) { return to >= 0.5; });
    }
    template <typename Word, typename Value, std::size_t Count>
    void word(std::string_view, Word& value,
              const std::array<SettingWord<Value>, Count>& words) noexcept
    {
        if (left_-- != 0) {
            return;
        }
        if constexpr (!std::is_const_v<Word>) {
            if (to_ != nullptr) {
                const double place = std::round(*to_);
                value = words[place > 0.0 ? std::min(static_cast<std::size_t>(place), Count - 1)
                                          : 0]
                            .value;
            }
        }
        const auto found = std::ranges::find(words, value, &SettingWord<Value>::value);
        value_ = static_cast<double>(found - words.begin());
    }
    template <typename Items>
    void each(std::string_view, Items& items, std::size_t) noexcept
    {
        for (auto& item : items) {
            std::remove_cvref_t<decltype(item)>::describe(item, *this);
        }
    }
    template <typename Text>
    constexpr void text(std::string_view, Text&) noexcept
    {}
    template <typename Whole>
    constexpr void id(std::string_view, Whole&) noexcept
    {}
    template <typename Items>
    void any(std::string_view, Items&, std::size_t) noexcept
    {} // those that come and go have no place in the table

private:
    template <typename Value, typename Nearest>
    constexpr void at(Value& value, const Nearest& nearest) noexcept
    {
        if (left_-- != 0) {
            return;
        }
        if constexpr (!std::is_const_v<Value>) {
            if (to_ != nullptr) {
                value = nearest(*to_);
            }
        }
        value_ = static_cast<double>(value);
    }

    std::size_t left_;
    const double* to_;
    double value_ = 0.0;
};

} // namespace detail

// The value of a setting, as modulation has it: 0 for one that it does not have.
template <CvTool Kind>
[[nodiscard]] double setting_of(const Kind& tool, std::size_t setting) noexcept
{
    detail::SettingAt at(setting);
    Kind::describe(tool, at);
    return at.value();
}
// Sets it to the nearest value that it can have.
template <CvTool Kind>
void set_modulator_setting(Kind& tool, std::size_t setting, double value) noexcept
{
    detail::SettingAt at(setting, &value);
    Kind::describe(tool, at);
}

// What the inputs of its module are set to: volts, or a place on the travel (CvInputKind).
[[nodiscard]] double cv_input_of(const EffectSetting& setting, double value) noexcept;
template <CvTool Kind>
[[nodiscard]] std::vector<double> cv_inputs_of(const Kind& tool)
{
    std::vector<double> inputs;
    for (const EffectSetting& setting : tool.settings()) {
        inputs.push_back(cv_input_of(setting, setting_of(tool, inputs.size())));
    }
    return inputs;
}

} // namespace evenflow::engine
