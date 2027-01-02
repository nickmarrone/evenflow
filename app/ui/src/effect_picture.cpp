// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/effect_picture.hpp>

#include <evenflow/app/spectrum.hpp>
#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/lfo.hpp>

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

// What a sine at full scale comes out as, in time with it: `cycles` of them, once it has settled.
constexpr std::size_t frames_a_cycle = 240; // 200 Hz at 48 kHz
std::vector<double> sine_through(EffectKind kind, std::span<const double> values,
                                 std::size_t cycles)
{
    constexpr std::size_t settling = 20;
    const auto& settings = engine::effect_type(kind).settings;
    std::vector<engine::DestinationBlock> blocks(settings.size());
    for (std::size_t n = 0; n < blocks.size(); ++n) {
        blocks[n].value = settings[n].base_of(values[n]);
    }
    const std::unique_ptr<engine::BuiltInEffect> effect =
        engine::make_built_in_effect(kind, 48000.0, 0, values);
    std::vector<double> left((settling + cycles + 1) * frames_a_cycle);
    for (std::size_t n = 0; n < left.size(); ++n) {
        left[n] = std::sin(2.0 * std::numbers::pi * static_cast<double>(n % frames_a_cycle)
                           / static_cast<double>(frames_a_cycle));
    }
    std::vector<double> right = left;
    for (std::size_t first = 0; first < left.size(); first += frames_a_cycle) {
        effect->process(blocks, {.seconds_per_frame = 1.0 / 48000.0}, left.data() + first,
                        right.data() + first, frames_a_cycle);
    }
    const auto from =
        static_cast<std::ptrdiff_t>(settling * frames_a_cycle + effect->latency());
    return {left.begin() + from,
            left.begin() + from + static_cast<std::ptrdiff_t>(cycles * frames_a_cycle + 1)};
}

// Heights about the middle, with room for what is above full scale.
void fit(std::vector<double>& heights)
{
    double most = 1.0;
    for (const double height : heights) {
        most = std::max(most, std::abs(height));
    }
    for (double& height : heights) {
        height = 0.5 + 0.46 * height / most;
    }
}

// `curve_values`: the settings without what goes by the frequency, and at the quality that has
// no delay.
EffectPicture shape_picture(EffectKind kind, std::span<const double> values,
                            std::span<const double> curve_values, const std::string& words)
{
    EffectPicture picture;
    picture.wave = sine_through(kind, values, 2);
    // Over one cycle the sine goes over each value twice: up, and down again. What is between
    // the two is what is late in the effect, not its curve.
    const std::vector<double> cycle = sine_through(kind, curve_values, 2);
    const auto at = [&](double turn) {
        const double place = turn * static_cast<double>(frames_a_cycle);
        const auto whole = static_cast<std::size_t>(place);
        const double share = place - static_cast<double>(whole);
        return cycle[whole] + share * (cycle[whole + 1] - cycle[whole]);
    };
    constexpr int points = 97;
    for (int n = 0; n < points; ++n) {
        const double in = 2.0 * n / (points - 1) - 1.0;
        const double turn = std::asin(in) / (2.0 * std::numbers::pi); // from -1/4 to 1/4
        picture.curve.push_back(0.5 * (at(1.0 + turn) + at(0.5 - turn)));
    }
    fit(picture.wave);
    fit(picture.curve);
    picture.words = words;
    return picture;
}

std::string choice_name(EffectKind kind, std::size_t setting, double value)
{
    const auto& choices = engine::effect_type(kind).settings[setting].choices;
    const auto place = static_cast<std::size_t>(std::max(value, 0.0));
    return std::string(choices[std::min(place, choices.size() - 1)].name);
}

EffectPicture saturator_picture(std::span<const double> values)
{
    using S = engine::SaturatorSetting;
    std::vector<double> curve(values.begin(), values.end());
    curve[S::quality] = engine::EffectQuality::live;
    curve[S::colour] = 0.0;
    return shape_picture(EffectKind::saturator, values, curve,
                         choice_name(EffectKind::saturator, S::curve, values[S::curve]) + ", driven by "
                             + with_unit(values[S::drive], 1, "dB"));
}

EffectPicture distortion_picture(std::span<const double> values)
{
    using D = engine::DistortionSetting;
    std::vector<double> curve(values.begin(), values.end());
    curve[D::quality] = engine::EffectQuality::live;
    curve[D::low_cut] = 20.0;
    for (const std::size_t setting :
         {D::tightness, D::low, D::middle, D::high, D::crush, D::speaker}) {
        curve[setting] = 0.0;
    }
    const auto name = [&](std::size_t setting) {
        return choice_name(EffectKind::distortion, setting, values[setting]);
    };
    return shape_picture(EffectKind::distortion, values, curve,
                         name(D::first_curve) + " and " + name(D::second_curve) + ", driven by "
                             + with_unit(values[D::drive], 1, "dB"));
}

EffectPicture chorus_picture(std::span<const double> values)
{
    using C = engine::ChorusSetting;
    const double delay = values[C::delay];
    const double depth = values[C::depth];
    const int voices = 1 + static_cast<int>(std::clamp(values[C::voices], 0.0, 3.0));
    engine::Lfo lfo;
    lfo.waveform = engine::lfo_waveform_words[std::min(
                       static_cast<std::size_t>(std::max(values[C::lfo_waveform], 0.0)),
                       engine::lfo_waveform_words.size() - 1)]
                       .value;
    const auto [least, most] =
        std::ranges::minmax(std::array{delay - depth, delay + depth});
    // One cycle of the LFO across, and from no delay up to the longest there can be.
    EffectPicture picture;
    for (int voice = 0; voice < voices; ++voice) {
        std::vector<double> heights;
        for (std::size_t n = 0; n < curve_points; ++n) {
            const double place = static_cast<double>(n) / static_cast<double>(curve_points)
                                 + static_cast<double>(voice) / voices;
            const double late =
                delay
                + depth
                      * engine::lfo_output(lfo, place - std::floor(place),
                                           static_cast<std::uint64_t>(place));
            heights.push_back(std::clamp(late / 50.0, 0.0, 1.0));
        }
        if (voice == 0) {
            picture.curve = std::move(heights);
        } else {
            picture.voices.push_back(std::move(heights));
        }
    }
    picture.words = std::to_string(voices) + (voices == 1 ? " voice" : " voices") + " a side, "
                    + with_unit(std::max(least, 0.0), 1, "ms") + " to " + with_unit(most, 1, "ms")
                    + " late";
    return picture;
}

// The response of one that takes notches out, and where they are.
EffectPicture notches_picture(EffectKind kind, std::span<const double> values)
{
    constexpr double lowest_db = -36.0;
    constexpr double highest_db = 24.0;
    EffectPicture picture;
    const std::vector<double> frequencies = picture_frequencies(2 * curve_points - 1);
    const std::vector<double> levels = effect_response_db(kind, values, frequencies);
    std::vector<double> notches;
    for (std::size_t n = 0; n < levels.size(); ++n) {
        picture.curve.push_back(
            std::clamp((levels[n] - lowest_db) / (highest_db - lowest_db), 0.0, 1.0));
        if (n > 0 && n + 1 < levels.size() && levels[n] < levels[n - 1]
            && levels[n] <= levels[n + 1] && levels[n] < -6.0) {
            notches.push_back(frequencies[n]);
        }
    }
    if (notches.empty()) {
        picture.words = "No notches";
        return picture;
    }
    picture.words = notches.size() == 1 ? "A notch at " : "Notches at ";
    constexpr std::size_t named = 3;
    for (std::size_t n = 0; n < std::min(notches.size(), named); ++n) {
        picture.words += (n == 0 ? "" : ", ") + frequency_text(notches[n]);
    }
    if (notches.size() > named) {
        picture.words += " and " + std::to_string(notches.size() - named) + " more";
    }
    return picture;
}

EffectPicture phaser_picture(std::span<const double> values)
{
    // Where the LFO and the envelope leave it.
    std::vector<double> at_rest(values.begin(), values.end());
    at_rest[engine::PhaserSetting::depth] = 0.0;
    at_rest[engine::PhaserSetting::follow] = 0.0;
    return notches_picture(EffectKind::phaser, at_rest);
}

EffectPicture flanger_picture(std::span<const double> values)
{
    using F = engine::FlangerSetting;
    std::vector<double> at_rest(values.begin(), values.end());
    at_rest[F::depth] = 0.0;
    if (values[F::through_zero] >= 0.5) {
        // In the middle of its way there is nothing to see: so it is shown at the end of it.
        at_rest[F::through_zero] = 0.0;
        at_rest[F::delay] = std::max(values[F::depth], 0.05);
    }
    return notches_picture(EffectKind::flanger, at_rest);
}

} // namespace

bool has_effect_picture(EffectKind kind) noexcept
{
    return kind == EffectKind::eq || kind == EffectKind::filter
           || kind == EffectKind::classic_filter || kind == EffectKind::delay
           || kind == EffectKind::reverb || kind == EffectKind::saturator
           || kind == EffectKind::distortion || kind == EffectKind::chorus
           || kind == EffectKind::phaser || kind == EffectKind::flanger;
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
    case EffectKind::classic_filter: {
        std::vector<double> at_rest(values.begin(), values.end());
        at_rest[engine::ClassicFilterSetting::drive] = 0.0;
        return response_picture(kind, at_rest, -48.0, 36.0);
    }
    case EffectKind::delay:
        return delay_picture(values, tempo);
    case EffectKind::reverb:
        return reverb_picture(values);
    case EffectKind::saturator:
        return saturator_picture(values);
    case EffectKind::distortion:
        return distortion_picture(values);
    case EffectKind::chorus:
        return chorus_picture(values);
    case EffectKind::phaser:
        return phaser_picture(values);
    case EffectKind::flanger:
        return flanger_picture(values);
    default:
        return {};
    }
}

} // namespace evenflow::app
