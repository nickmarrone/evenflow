// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a kind of CV module is to the rest (modulator.hpp lists them): it says by itself what it
// is called, what its settings and outputs are, and makes the CvModule that it runs as. All that
// goes for every module goes by that, so that a new kind is a file of its own and a line in the
// list (ADR 0024).
//
// The inputs of its module are its settings, one for one: those that its describe() lists
// (settings.hpp), in the same order as its table settings() has them. What it lists after those
// is saved with it but is no input. Level and Bias, where a kind has them, come first in the
// table and last among the inputs; the Modulator keeps them (modulator.hpp).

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

struct CurveOfClip;
struct CvInput;
class Tuning;

// The word for a kind in the file, its name, what the name of a new one starts with before its
// number, and the letter of its tag (MOD-23), another for each kind: "step_sequencer",
// "Sequencer", "SEQ" and Q.
struct ModuleWords {
    const char* word;
    const char* name;
    const char* stem;
    char letter;
};

// What a module is made with, besides the settings of its kind.
struct ModuleMaking {
    std::uint64_t seed = 0;       // picks what is random in it (TOOL-7)
    CvRange range = cv_bipolar;   // of its first output, for a kind with Level and Bias
    bool rate_moves = false;      // something else than the user sets how fast it runs
    const std::vector<CurveOfClip>* clips = nullptr;    // of its track
    const std::vector<CvInput>* device_inputs = nullptr; // those that the audio device has
    const Tuning* tuning = nullptr;                     // the Project's, if it changes anything
};

template <typename Kind>
concept ModuleKind = requires(const Kind& kind, std::size_t output, const ModuleMaking& making) {
    { Kind::words } -> std::convertible_to<const ModuleWords&>;
    // As many as it has now: with a channel more there are more.
    { kind.settings() } -> std::same_as<std::span<const EffectSetting>>;
    { kind.output_count() } -> std::same_as<std::size_t>;
    // Empty where there is only one, or for the one that is the module itself.
    { kind.output_name(output) } -> std::same_as<std::string>;
    // Whether the usual range of an output is 0 to 10 V instead of -5 to +5 V (TOOL-43).
    { kind.one_way(output) } -> std::same_as<bool>;
    // Whether it only ever is a gate, on or off (TOOL-33).
    { kind.is_gate(output) } -> std::same_as<bool>;
    { kind.module(making) } -> std::same_as<std::unique_ptr<CvModule>>;
};

// What only some kinds say, and only where it is so:
//   has_level_and_bias  the Level and Bias of its first output (MOD-20)
//   runs_per_voice      there can be a copy of it for each voice (TOOL-6, TOOL-73)
//   hears_any_per_voice also where its inputs hear what has one value for all (VOX-1)
//   notes_start_it      a new one is started by the notes of its track (TOOL-47)
//   drawn_by_notes      its module has one input more, by which each note has other values
//   takes_notes, has_notes_jacks, sends_notes   (TOOL-51)
template <typename Kind>
inline constexpr bool shaped = requires { requires Kind::has_level_and_bias; };
template <typename Kind>
inline constexpr bool drawn_by_notes = requires { requires Kind::drawn_by_notes; };

// One that a gate can start anew: started_by() is the setting where that comes in (TOOL-47).
template <typename Kind>
concept StartedKind = ModuleKind<Kind> && requires {
    { Kind::started_by() } -> std::same_as<std::size_t>;
};
// And one that goes by how hard, in volts, which comes in at struck_by().
template <typename Kind>
concept StruckKind = StartedKind<Kind> && requires {
    { Kind::struck_by() } -> std::same_as<std::size_t>;
};

// One with channels that go into its output Mix, but for those whose own output is patched
// (TOOL-9). After its settings its module has an input more for each channel, from 0 to 1: how far
// that is left out. Being an input, it moves over without a click when a cable comes or goes.
template <typename Kind>
concept MixingKind = ModuleKind<Kind> && requires(const Kind& kind, std::size_t channel) {
    kind.channels.size();
    { Kind::output(channel) } -> std::same_as<std::size_t>;
    { Kind::mix } -> std::convertible_to<std::size_t>;
};

// The places of a Modulator's settings that are Destinations (MOD-19) begin with Level and
// Bias, for a kind that has them, and then come its own. The LFO's x10 switch is not one:
// it is a range of the Rate control, not something the output does.
struct ModulatorSetting {
    static constexpr std::size_t level = 0;
    static constexpr std::size_t bias = 1;
};
template <typename Kind>
inline constexpr std::size_t first_own_setting = shaped<Kind> ? ModulatorSetting::bias + 1 : 0;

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
    // Its place among "off", `least`, ... `most`.
    template <typename Whole>
    void whole_or_off(std::string_view, Whole& value, int least, int most) noexcept
    {
        int place = value < least ? 0 : value - least + 1;
        at(place, [&](double to) {
            return to > 0.0 ? static_cast<int>(
                                  std::min(std::round(to), static_cast<double>(most - least + 1)))
                            : 0;
        });
        if constexpr (!std::is_const_v<Whole>) {
            if (set_) {
                value = place == 0 ? 0 : place + least - 1;
            }
        }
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
    template <typename Numbers, typename Count>
    constexpr void numbers(std::string_view, Numbers&, Count&, double, double) noexcept
    {}
    template <typename Track>
    constexpr void track(std::string_view, Track&) noexcept
    {}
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
        set_ = left_ == 0 && to_ != nullptr;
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
    bool set_ = false; // by the last call of at()
};

} // namespace detail

namespace detail {

// Whether the kind keeps no value for it: Level and Bias are the Modulator's, and into a kind
// that has those a voltage only comes by a cable.
template <typename Kind>
[[nodiscard]] bool keeps_none(const Kind& kind, std::size_t setting) noexcept
{
    if constexpr (shaped<Kind>) {
        return setting < first_own_setting<Kind> || setting >= kind.settings().size()
               || kind.settings()[setting].volts;
    } else {
        return setting >= kind.settings().size();
    }
}

} // namespace detail

// The value of a setting of its own, as modulation has it: 0 for one that it keeps none for.
// Not on the audio thread: a kind may make its table of settings when it is first asked for it.
template <ModuleKind Kind>
[[nodiscard]] double setting_of(const Kind& kind, std::size_t setting) noexcept
{
    if (detail::keeps_none(kind, setting)) {
        return 0.0;
    }
    detail::SettingAt at(setting - first_own_setting<Kind>);
    Kind::describe(kind, at);
    return at.value();
}
// Sets it to the nearest value that it can have, if it keeps one.
template <ModuleKind Kind>
void set_modulator_setting(Kind& kind, std::size_t setting, double value) noexcept
    EVENFLOW_REALTIME
{
    if (detail::keeps_none(kind, setting)) {
        return;
    }
    detail::SettingAt at(setting - first_own_setting<Kind>, &value);
    Kind::describe(kind, at);
}

// What the inputs of its module are set to: volts, or a place on the travel (CvInputKind).
[[nodiscard]] double cv_input_of(const EffectSetting& setting, double value) noexcept;
template <ModuleKind Kind>
[[nodiscard]] std::vector<double> cv_inputs_of(const Kind& kind, double level = 1.0,
                                               double bias = 0.0)
{
    const std::span<const EffectSetting> settings = kind.settings();
    std::vector<double> inputs;
    for (std::size_t n = first_own_setting<Kind>; n < settings.size(); ++n) {
        inputs.push_back(cv_input_of(settings[n], setting_of(kind, n)));
    }
    if constexpr (StruckKind<Kind>) {
        inputs[Kind::struck_by() - first_own_setting<Kind>] = cv_gate_volts; // as hard as can be
    }
    if constexpr (drawn_by_notes<Kind>) {
        inputs.push_back(0.0);
    }
    if constexpr (shaped<Kind>) {
        inputs.push_back(cv_input_of(settings[ModulatorSetting::level], level));
        inputs.push_back(cv_input_of(settings[ModulatorSetting::bias], bias));
    }
    return inputs;
}
// The input of its module that a setting goes to, of so many inputs.
template <ModuleKind Kind>
[[nodiscard]] constexpr std::size_t cv_input_for(std::size_t setting, std::size_t inputs) noexcept
{
    if constexpr (shaped<Kind>) {
        return setting == ModulatorSetting::level  ? inputs - 2
               : setting == ModulatorSetting::bias ? inputs - 1
                                                   : setting - first_own_setting<Kind>;
    } else {
        return setting;
    }
}

} // namespace evenflow::engine
