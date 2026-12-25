// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the kinds of CV tool (cv_tool.hpp) have in common on the inside: their tables of
// settings, and their modules. Internal.

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/cv_tool.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/step_sequencer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace evenflow::engine::detail {

// The keys and names of the settings of something that a tool has several of, each with its
// number: "level_2" and "Level 2". It has to be a constexpr variable of its own, which
// numbered() then points into.
template <std::size_t Items, std::size_t Each>
struct NumberedText {
    static constexpr std::size_t room = 32;
    std::array<std::array<char, room>, Items * Each> keys{};
    std::array<std::array<char, room>, Items * Each> names{};
};

template <std::size_t Items, std::size_t Each>
[[nodiscard]] constexpr NumberedText<Items, Each>
numbered_text(const std::array<EffectSetting, Each>& settings)
{
    const auto put = [](auto& into, std::string_view text, char between, std::size_t number) {
        std::size_t at = 0;
        for (const char each : text) {
            into[at++] = each;
        }
        into[at++] = between;
        if (number >= 10) {
            into[at++] = static_cast<char>('0' + number / 10);
        }
        into[at++] = static_cast<char>('0' + number % 10);
    };
    NumberedText<Items, Each> all;
    for (std::size_t n = 0; n < Items * Each; ++n) {
        put(all.keys[n], settings[n % Each].key, '_', n / Each + 1);
        put(all.names[n], settings[n % Each].name, ' ', n / Each + 1);
    }
    return all;
}

template <std::size_t Items, std::size_t Each>
[[nodiscard]] constexpr std::array<EffectSetting, Items * Each>
numbered(const std::array<EffectSetting, Each>& settings, const NumberedText<Items, Each>& text)
{
    std::array<EffectSetting, Items * Each> all{};
    for (std::size_t n = 0; n < all.size(); ++n) {
        all[n] = settings[n % Each];
        all[n].key = text.keys[n].data();
        all[n].name = text.names[n].data();
        all[n].starts_group = n % Each == 0;
    }
    return all;
}

// Two tables, one after the other.
template <std::size_t First, std::size_t Second>
[[nodiscard]] constexpr std::array<EffectSetting, First + Second>
joined(const std::array<EffectSetting, First>& first, const std::array<EffectSetting, Second>& second)
{
    std::array<EffectSetting, First + Second> all{};
    std::ranges::copy(first, all.begin());
    std::ranges::copy(second, all.begin() + First);
    return all;
}

// The lengths of something synced. Their words are their names too.
inline constexpr auto cycle_choices = [] {
    std::array<EffectSettingChoice, lfo_cycle_words.size()> choices{};
    for (std::size_t n = 0; n < choices.size(); ++n) {
        choices[n] = {.word = lfo_cycle_words[n].word, .name = lfo_cycle_words[n].word};
    }
    return choices;
}();

// The orders of steps.
inline constexpr std::array<EffectSettingChoice, step_direction_words.size()> direction_choices{{
    {.word = "forward", .name = "Forward"},
    {.word = "backward", .name = "Backward"},
    {.word = "there_and_back", .name = "There and Back"},
    {.word = "random", .name = "Random Order"},
}};

// A time from 0, fine at the bottom, where most are; one that is synced instead; and a bend.
[[nodiscard]] constexpr EffectSetting time_setting(std::string_view key, std::string_view name,
                                                   double most, double initial = 0.0)
{
    return {.key = key,
            .name = name,
            .max = most,
            .initial = initial,
            .unit = "s",
            .decimals = 3,
            .curve = EffectSetting::Curve::cubic};
}
[[nodiscard]] constexpr EffectSetting cycle_setting(std::string_view key, std::string_view name,
                                                    double initial)
{
    return {.key = key,
            .name = name,
            .type = EffectSetting::Type::list,
            .max = static_cast<double>(cycle_choices.size() - 1),
            .initial = initial,
            .choices = cycle_choices};
}
[[nodiscard]] constexpr EffectSetting bend_setting(std::string_view key, std::string_view name)
{
    return {.key = key, .name = name, .min = -1.0, .decimals = 2};
}

// An input for a voltage.
[[nodiscard]] constexpr EffectSetting volts_input(std::string_view key, std::string_view name,
                                                  double most, double least)
{
    return {.key = key,
            .name = name,
            .min = least,
            .max = most,
            .unit = "V",
            .decimals = 2,
            .volts = true};
}
[[nodiscard]] constexpr EffectSetting volts_input(std::string_view key, std::string_view name,
                                                  double most)
{
    return volts_input(key, name, most, -most);
}
[[nodiscard]] constexpr EffectSetting gate_input(std::string_view key, std::string_view name,
                                                 double most)
{
    EffectSetting setting = volts_input(key, name, most);
    setting.gate = true;
    return setting;
}

// Which of the inputs of a tool, if they are in volts, are read as on or off.
struct GateInputs {
    std::size_t first = 0;
    std::size_t count = 0;
    [[nodiscard]] constexpr bool has(std::size_t input) const noexcept
    {
        return input >= first && input - first < count;
    }
};
inline constexpr GateInputs all_gates{.count = std::numeric_limits<std::size_t>::max()};
[[nodiscard]] constexpr GateInputs gate_at(std::size_t input) noexcept
{
    return {.first = input, .count = 1};
}

// A module whose inputs are the settings of a tool.
class CvToolModule : public CvModule {
public:
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.inputs = in_, .outputs = out_};
    }

protected:
    template <CvTool Kind>
    explicit CvToolModule(const Kind& tool, GateInputs gates = {}, std::size_t further = 0)
    {
        for (const EffectSetting& setting : tool.settings()) {
            ranges_.push_back(setting.range());
            const CvInputKind in_volts =
                gates.has(in_.size()) ? CvInputKind::gate : CvInputKind::voltage;
            in_.push_back({.kind = setting.volts                ? in_volts
                                   : ranges_.back().steps > 0 ? CvInputKind::choice
                                                              : CvInputKind::control});
        }
        known_.resize(ranges_.size());
        // Those from 0 to 1 that are no settings. value() does not know them.
        in_.resize(in_.size() + further, {.kind = CvInputKind::control});
        for (std::size_t n = 0; n < tool.output_count(); ++n) {
            out_.push_back(tool.one_way(n) ? cv_unipolar : cv_bipolar);
        }
    }

    // A setting, or the volts of an input, where the stretch begins and where it ends.
    [[nodiscard]] std::pair<double, double> value(const CvStretch& stretch,
                                                  std::size_t input) const noexcept
        EVENFLOW_REALTIME
    {
        const CvReading in = stretch.in(input);
        if (ranges_[input].volts) {
            return {in.from, in.to};
        }
        // Most settings stand, and a range may take a power.
        Known& known = known_[input];
        if (in.from != known.at) {
            known = {.at = in.from, .value = ranges_[input].value_at(in.from)};
        }
        const double from = known.value;
        return {from, in.to == in.from ? from : ranges_[input].value_at(in.to)};
    }

    // Adds the volts of an input to an output that is a sum (CvStretch::sums()).
    void sum_up(CvStretch& stretch, std::size_t output, std::size_t input,
                double by) const noexcept EVENFLOW_REALTIME
    {
        if (stretch.patched(input)) {
            stretch.gain(output, input, by);
        } else {
            stretch.add(output, by * value(stretch, input).first);
        }
    }

private:
    struct Known {
        double at = std::numeric_limits<double>::quiet_NaN();
        double value = 0.0;
    };

    std::vector<DestinationRange> ranges_;
    mutable std::vector<Known> known_; // the last worked out, by the input
    std::vector<CvInputPort> in_;
    std::vector<CvRange> out_;
};

// A gate that a module strikes by itself, for a short time.
class CvPulse {
public:
    static constexpr double usual_seconds = 0.005;

    // Off the audio thread.
    void prepare(double sample_rate, double seconds = usual_seconds)
    {
        whole_ = std::max<std::int64_t>(1, std::llround(seconds * sample_rate));
    }
    // At the start of each run.
    void go_on(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        left_ = std::max<std::int64_t>(0, left_ - stretch.elapsed());
    }
    // If it is on, it falls for no time first.
    void strike() noexcept EVENFLOW_REALTIME
    {
        falls_ = left_ > 0;
        left_ = whole_;
    }
    // Its volts over the stretch, which it cuts where it changes.
    [[nodiscard]] double volts(CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        if (std::exchange(falls_, false)) {
            stretch.cut(0);
            return 0.0;
        }
        if (left_ > 0) {
            stretch.cut(left_);
        }
        return left_ > 0 ? cv_gate_volts : 0.0;
    }
    [[nodiscard]] bool on() const noexcept EVENFLOW_REALTIME { return left_ > 0; }
    void take_over_from(const CvPulse& previous) noexcept EVENFLOW_REALTIME
    {
        left_ = std::min(previous.left_, whole_);
        falls_ = previous.falls_;
    }

private:
    std::int64_t whole_ = 1; // in frames
    std::int64_t left_ = 0;
    bool falls_ = false;
};

// How many frames a synced length takes, by its place in the list, at the transport's tempo.
[[nodiscard]] inline double synced_frames(const ModulationTime& time, double place) noexcept
    EVENFLOW_REALTIME
{
    const auto length = std::min(static_cast<std::size_t>(std::max(0L, std::lround(place))),
                                 lfo_cycle_words.size() - 1);
    const Tick ticks = lfo_cycle_words[length].value.ticks(time.ticks_per_bar);
    return time.ticks_per_frame > 0.0 ? static_cast<double>(ticks) / time.ticks_per_frame : 0.0;
}

// The series of random values of a module with that seed, for one of its sequences.
[[nodiscard]] constexpr std::uint64_t seed_for(std::uint64_t seed, int sequence) noexcept
{
    constexpr std::uint64_t spread = 0x9e3779b97f4a7c15U; // so that no two of them meet
    return seed ^ (static_cast<std::uint64_t>(sequence) * spread);
}

// Of a line that runs from one value to the other over `length` frames: the first whole frame
// after its start where it has come to 0, or `length` if it does not on the way.
[[nodiscard]] inline std::int64_t frames_to_zero(double from, double to,
                                                 std::int64_t length) noexcept EVENFLOW_REALTIME
{
    if (from == 0.0 || (from < 0.0) == (to < 0.0)) {
        return length;
    }
    const double at = std::ceil(static_cast<double>(length) * (from / (from - to)));
    return std::clamp<std::int64_t>(static_cast<std::int64_t>(at), 1,
                                    std::max<std::int64_t>(length, 1));
}

// The last whole frame before that, where a line that is bent there has its corner: from there on
// one frame at a time is exact. At least 1.
[[nodiscard]] inline std::int64_t frames_before_zero(double from, double to,
                                                     std::int64_t length) noexcept
    EVENFLOW_REALTIME
{
    if (from == 0.0 || (from < 0.0) == (to < 0.0)) {
        return length;
    }
    const double at = std::floor(static_cast<double>(length) * (from / (from - to)) + 1.0e-9);
    return std::clamp<std::int64_t>(static_cast<std::int64_t>(at), 1,
                                    std::max<std::int64_t>(length, 1));
}

} // namespace evenflow::engine::detail
