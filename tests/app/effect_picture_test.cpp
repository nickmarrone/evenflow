// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/effect_picture.hpp>

#include <evenflow/engine/effect_type.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <vector>

using Catch::Approx;
using namespace evenflow::app;
using evenflow::engine::DelaySetting;
using evenflow::engine::EffectKind;
using evenflow::engine::EqSetting;
using evenflow::engine::FilterSetting;
using evenflow::engine::ReverbSetting;
using evenflow::engine::Tempo;

namespace {

std::vector<double> values_of(EffectKind kind)
{
    return evenflow::engine::effect_type(kind).initial();
}

} // namespace

TEST_CASE("The filter's picture is its response", "[app][FX-8][UI-81]")
{
    std::vector<double> values = values_of(EffectKind::filter);
    values[FilterSetting::frequency] = 1000.0;
    const std::array<double, 3> at{100.0, 1000.0, 4000.0};
    // FLT-2: a Butterworth response, 24 dB per octave.
    std::vector<double> levels = effect_response_db(EffectKind::filter, values, at);
    CHECK(levels[0] == Approx(0.0).margin(0.1));
    CHECK(levels[1] == Approx(-3.0).margin(0.2));
    CHECK(levels[2] < -45.0);

    values[FilterSetting::resonance] = 60.0;
    levels = effect_response_db(EffectKind::filter, values, at);
    CHECK(levels[1] > 6.0);

    // The drive, the envelope and the LFO move nothing in it.
    const EffectPicture still = effect_picture(EffectKind::filter, values, Tempo::from_bpm(120.0));
    values[FilterSetting::lfo] = 4.0;
    values[FilterSetting::drive] = 24.0;
    CHECK(effect_picture(EffectKind::filter, values, Tempo::from_bpm(120.0)).curve == still.curve);
    CHECK(std::ranges::max(still.curve) <= 1.0);
    CHECK(still.words.starts_with("Loudest at "));
}

TEST_CASE("The EQ's picture has its curve and its splits", "[app][FX-8][UI-81]")
{
    std::vector<double> values = values_of(EffectKind::eq);
    const EffectPicture flat = effect_picture(EffectKind::eq, values, Tempo::from_bpm(120.0));
    CHECK(std::ranges::all_of(flat.curve, [](double y) { return std::abs(y - 0.5) < 0.01; }));
    REQUIRE(flat.marks.size() == 2);
    CHECK(flat.marks[0] < flat.marks[1]);

    values[EqSetting::high] = 6.0;
    values[EqSetting::low_kill] = 1.0;
    const EffectPicture shaped = effect_picture(EffectKind::eq, values, Tempo::from_bpm(120.0));
    CHECK(shaped.curve.front() == 0.0);
    CHECK(shaped.curve.back() == Approx(0.5 + 6.0 / 48.0).margin(0.01));
}

TEST_CASE("The delay's picture has its echoes", "[app][FX-8][UI-81]")
{
    std::vector<double> values = values_of(EffectKind::delay);
    values[DelaySetting::synced] = 0.0;
    values[DelaySetting::left_time] = 200.0;
    values[DelaySetting::feedback] = 50.0;
    EffectPicture picture = effect_picture(EffectKind::delay, values, Tempo::from_bpm(120.0));
    REQUIRE(picture.bars.size() == 8);
    CHECK(picture.bars[1].at == Approx(2.0 * picture.bars[0].at));
    CHECK(picture.bars[1].height < picture.bars[0].height);
    CHECK(picture.words == "Left every 200 ms, right every 200 ms");

    // No feedback: one echo. Frozen: they stay as loud.
    values[DelaySetting::feedback] = 0.0;
    CHECK(effect_picture(EffectKind::delay, values, Tempo::from_bpm(120.0)).bars.size() == 1);
    values[DelaySetting::freeze] = 1.0;
    picture = effect_picture(EffectKind::delay, values, Tempo::from_bpm(120.0));
    CHECK(picture.bars.front().height == picture.bars.back().height);

    // From side to side; and a synced time follows the tempo: a dotted eighth.
    values[DelaySetting::freeze] = 0.0;
    values[DelaySetting::feedback] = 80.0;
    values[DelaySetting::ping_pong] = 1.0;
    values[DelaySetting::synced] = 1.0;
    picture = effect_picture(EffectKind::delay, values, Tempo::from_bpm(60.0));
    REQUIRE(picture.bars.size() == 8);
    CHECK_FALSE(picture.bars[0].faint);
    CHECK(picture.bars[1].faint);
    CHECK(picture.words == "Left every 750 ms, right every 750 ms");
}

TEST_CASE("The reverb's picture dies away as its Decay says", "[app][FX-8][UI-81]")
{
    std::vector<double> values = values_of(EffectKind::reverb);
    const EffectPicture picture = effect_picture(EffectKind::reverb, values, Tempo::from_bpm(120.0));
    REQUIRE_FALSE(picture.curve.empty());
    CHECK(std::ranges::max(picture.curve) > 0.7);
    CHECK(picture.curve.back() < 0.05);
    CHECK(picture.fainter_curve[80] < picture.curve[80]); // the highs go first
    CHECK(picture.bars.size() == 6);
    CHECK(picture.words == "60 dB down after 2.0 s, the highs after 1.0 s");

    values[ReverbSetting::freeze] = 1.0;
    CHECK(effect_picture(EffectKind::reverb, values, Tempo::from_bpm(120.0)).curve.back() > 0.7);
}
