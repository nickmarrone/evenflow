// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/effect_picture.hpp>

#include <evenflow/app/spectrum.hpp>
#include <evenflow/engine/built_in_effect.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <numbers>

namespace evenflow::app {

namespace {

using engine::DelaySetting;
using engine::EffectKind;
using engine::EqSetting;
using engine::FilterSetting;
using engine::ReverbSetting;

constexpr std::size_t curve_points = 193;

std::string with_unit(double value, int decimals, const char* unit)
{
    std::array<char, 48> text{};
    (void)std::snprintf(text.data(), text.size(), "%.*f %s", decimals, value, unit);
    return text.data();
}

std::string frequency_text(double hz)
{
    return hz < 1000.0 ? with_unit(hz, 0, "Hz") : with_unit(hz / 1000.0, 2, "kHz");
}

// How far across the curves a frequency is.
double across(double hz)
{
    const std::vector<double> ends = picture_frequencies(2);
    return std::clamp(std::log(hz / ends.front()) / std::log(ends.back() / ends.front()), 0.0, 1.0);
}

EffectPicture response_picture(EffectKind kind, std::span<const double> values, double lowest_db,
                               double highest_db)
{
    EffectPicture picture;
    const std::vector<double> frequencies = picture_frequencies(curve_points);
    const std::vector<double> levels = effect_response_db(kind, values, frequencies);
    for (const double db : levels) {
        picture.curve.push_back(std::clamp((db - lowest_db) / (highest_db - lowest_db), 0.0, 1.0));
    }
    const auto loudest = std::ranges::max_element(levels);
    picture.words = "Loudest at "
                    + frequency_text(frequencies[static_cast<std::size_t>(loudest - levels.begin())])
                    + ", " + with_unit(*loudest, 1, "dB");
    return picture;
}

EffectPicture delay_picture(std::span<const double> values, engine::Tempo tempo)
{
    const bool synced = values[DelaySetting::synced] >= 0.5;
    const bool linked = values[DelaySetting::linked] >= 0.5;
    const auto seconds = [&](std::size_t note, std::size_t time) {
        if (!synced) {
            return values[time] / 1000.0;
        }
        const auto choice = std::min(static_cast<std::size_t>(std::max(values[note], 0.0)),
                                     engine::DelayNote::count - 1);
        return static_cast<double>(engine::DelayNote::ticks[choice]) * 60.0
               / (tempo.bpm() * static_cast<double>(engine::ticks_per_quarter_note));
    };
    const double left = seconds(DelaySetting::left_note, DelaySetting::left_time);
    const double right =
        (linked ? left : seconds(DelaySetting::right_note, DelaySetting::right_time))
        * (1.0 + values[DelaySetting::offset] / 100.0);
    const bool ping_pong = values[DelaySetting::ping_pong] >= 0.5;
    const double feedback =
        values[DelaySetting::freeze] >= 0.5 ? 1.0 : values[DelaySetting::feedback] / 100.0;

    // Eight echoes of the slower side.
    constexpr int echoes = 8;
    const double span = (ping_pong ? (left + right) * echoes / 2.0 : std::max(left, right) * echoes)
                        * (1.0 + 0.5 / echoes);
    EffectPicture picture;
    // From full height for the first down to nothing 48 dB below it.
    const auto add = [&](double at, int round, bool faint) {
        const double height =
            feedback > 0.0 ? 0.9 * (1.0 + 20.0 * std::log10(feedback) * round / 48.0)
                           : (round == 0 ? 0.9 : 0.0);
        if (at <= span && height > 0.0) {
            picture.bars.push_back(
                {.at = at / span, .height = std::min(height, 1.0), .faint = faint});
        }
    };
    if (ping_pong) {
        // In at the left, and from side to side.
        double at = 0.0;
        for (int echo = 0; echo < echoes; ++echo) {
            at += echo % 2 == 0 ? left : right;
            add(at, echo, echo % 2 != 0);
        }
    } else {
        const bool same = std::abs(left - right) < 1e-9;
        for (int echo = 0; echo * std::min(left, right) < span && echo < 64; ++echo) {
            add((echo + 1) * left, echo, false);
            if (!same) {
                add((echo + 1) * right, echo, true);
            }
        }
    }
    picture.words = "Left every " + with_unit(left * 1000.0, 0, "ms") + ", right every "
                    + with_unit(right * 1000.0, 0, "ms");
    return picture;
}

EffectPicture reverb_picture(std::span<const double> values)
{
    const bool frozen = values[ReverbSetting::freeze] >= 0.5;
    const double pre_delay = values[ReverbSetting::pre_delay] / 1000.0;
    const double decay = std::max(values[ReverbSetting::decay], 0.01);
    const double highs = decay / std::max(values[ReverbSetting::damping_high], 0.01);
    const double span = pre_delay + decay;
    EffectPicture picture;
    const auto tail = [&](double sixty_db_after) {
        std::vector<double> heights;
        for (std::size_t n = 0; n < curve_points; ++n) {
            const double t =
                span * static_cast<double>(n) / static_cast<double>(curve_points - 1) - pre_delay;
            const double db = frozen ? 0.0 : -60.0 * t / sixty_db_after;
            // Its height halves every 12 dB, which shows the end of it too.
            heights.push_back(t < 0.0 ? 0.0 : 0.85 * std::exp2(db / 12.0));
        }
        return heights;
    };
    picture.curve = tail(decay);
    picture.fainter_curve = tail(highs);
    // The first reflections, within 80 ms or so, the space making them denser or wider apart.
    const double early = 0.85 * std::exp2(values[ReverbSetting::early] / 12.0);
    const double spread = 0.08 * std::exp2((values[ReverbSetting::size] - 50.0) / 50.0);
    int number = 0;
    for (const double at : {0.0, 0.14, 0.31, 0.45, 0.68, 1.0}) {
        const double x = (pre_delay + at * spread) / span;
        const double height = std::min(early * (1.0 - 0.09 * number++), 1.0);
        if (x <= 1.0 && height > 0.01) {
            picture.bars.push_back({.at = x, .height = height, .faint = true});
        }
    }
    picture.words = frozen ? std::string{"Goes on without end"}
                           : "60 dB down after " + with_unit(decay, 1, "s") + ", the highs after "
                                 + with_unit(highs, 1, "s");
    return picture;
}

} // namespace

bool has_effect_picture(EffectKind kind) noexcept
{
    return kind == EffectKind::eq || kind == EffectKind::filter || kind == EffectKind::delay
           || kind == EffectKind::reverb;
}

std::vector<double> effect_response_db(EffectKind kind, std::span<const double> values,
                                       std::span<const double> frequencies)
{
    constexpr double rate = 48000.0;
    constexpr std::size_t length = 8192;
    constexpr std::size_t block = 256;
    const auto& settings = engine::effect_type(kind).settings;
    std::vector<engine::DestinationBlock> blocks(settings.size());
    for (std::size_t n = 0; n < blocks.size(); ++n) {
        blocks[n].value = settings[n].base_of(values[n]);
    }
    const std::unique_ptr<engine::BuiltInEffect> effect =
        engine::make_built_in_effect(kind, rate, 0, values);
    std::vector<double> left(length);
    std::vector<double> right(length);
    constexpr double click = 1e-3; // too soft for anything in it to be driven
    left.front() = click;
    right.front() = click;
    for (std::size_t first = 0; first < length; first += block) {
        effect->process(blocks, {.seconds_per_frame = 1.0 / rate}, left.data() + first,
                        right.data() + first, block);
    }
    std::vector<double> levels;
    for (const double hz : frequencies) {
        // Goertzel's: one frequency of the click's answer.
        const double turn = 2.0 * std::numbers::pi * hz / rate;
        const double twice = 2.0 * std::cos(turn);
        double before = 0.0;
        double last = 0.0;
        for (const double sample : left) {
            const double now = sample + twice * last - before;
            before = last;
            last = now;
        }
        const double power = last * last + before * before - twice * last * before;
        levels.push_back(10.0 * std::log10(std::max(power, 1e-30) / (click * click)));
    }
    return levels;
}

EffectPicture effect_picture(EffectKind kind, std::span<const double> values, engine::Tempo tempo)
{
    switch (kind) {
    case EffectKind::eq: {
        EffectPicture picture = response_picture(kind, values, -24.0, 24.0);
        picture.marks = {across(values[EqSetting::low_split]), across(values[EqSetting::high_split])};
        return picture;
    }
    case EffectKind::filter: {
        // At rest: without the drive, and where the envelope and the LFO leave it.
        std::vector<double> at_rest(values.begin(), values.end());
        for (const std::size_t moves : {FilterSetting::drive, FilterSetting::envelope,
                                        FilterSetting::lfo}) {
            at_rest[moves] = 0.0;
        }
        return response_picture(kind, at_rest, -48.0, 36.0);
    }
    case EffectKind::delay:
        return delay_picture(values, tempo);
    case EffectKind::reverb:
        return reverb_picture(values);
    default:
        return {};
    }
}

} // namespace evenflow::app
