// SPDX-License-Identifier: AGPL-3.0-or-later

// The parametric EQ's picture in the chain model (PEQ-7, PEQ-8): its curves, the
// spectrum of what goes in or comes out, a band dragged on it, and Listen.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/spectrum.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/parametric_eq_curve.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <vector>

using namespace evenflow::app;
using evenflow::engine::AudioFormat;
using evenflow::engine::EffectKind;
using evenflow::engine::EffectSignal;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::ParametricEqSetting;
using evenflow::engine::ParametricEqTypes;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using Catch::Matchers::WithinAbs;

namespace {

std::vector<float> sine(double hz, double amplitude, std::size_t frames, double rate = 48000.0)
{
    std::vector<float> samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(
            amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(n) / rate));
    }
    return samples;
}

// The level the spectrum shows nearest to `hz`.
double level_near(const std::vector<double>& frequencies, const std::vector<double>& levels,
                  double hz)
{
    const auto nearest = std::ranges::min_element(frequencies, {}, [hz](double f) {
        return std::abs(std::log(f / hz));
    });
    return levels.at(static_cast<std::size_t>(std::distance(frequencies.begin(), nearest)));
}

struct EqRig {
    TempFolder scratch;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    ChainModel::Target target;
    evenflow::engine::DeviceId eq{};

    EqRig()
    {
        session.grid().select_track(0);
        target = chain.view().target;
        REQUIRE(chain.add_effect(target, EffectKind::parametric_eq).empty());
        eq = chain.view().effects.at(0).id;
    }

    [[nodiscard]] double stored(std::size_t band, ParametricEqSetting::Field field)
    {
        const auto& track = session.project().tracks().at(0);
        return track.device<evenflow::engine::EffectDevice>(eq)->values.at(
            ParametricEqSetting::band(band, field));
    }

    [[nodiscard]] ChainModel::ParametricEqPictureView picture()
    {
        const auto effect = chain.view().effects.at(0);
        REQUIRE(effect.parametric_eq);
        return *effect.parametric_eq;
    }
};

} // namespace

TEST_CASE("The spectrum reads a sine's level at its frequency", "[app][PEQ-7]")
{
    const auto frequencies = picture_frequencies(ChainModel::eq_picture_points);
    REQUIRE(frequencies.size() == ChainModel::eq_picture_points);
    CHECK_THAT(frequencies.front(), WithinAbs(20.0, 1e-9));
    CHECK_THAT(frequencies.back(), WithinAbs(20000.0, 1e-6));

    for (const double hz : {100.0, 1000.0, 1234.5, 9000.0}) {
        const auto levels = spectrum_db(sine(hz, 0.5, 4096), 48000.0, frequencies);
        CAPTURE(hz);
        // Half of full scale, within what a window and the spacing lose.
        CHECK_THAT(level_near(frequencies, levels, hz), WithinAbs(-6.02, 1.6));
        CHECK(level_near(frequencies, levels, hz * 4.0) < -50.0);
        CHECK(level_near(frequencies, levels, hz / 4.0) < -50.0);
    }
    const std::vector<float> silence(4096, 0.0f);
    for (const double level : spectrum_db(silence, 48000.0, frequencies)) {
        CHECK(level == spectrum_floor_db);
    }
}

TEST_CASE("Dragging a parametric EQ band is one undo step", "[app][PEQ-7][PEQ-2][FX-8]")
{
    EqRig rig;
    const std::size_t band = 2;
    const double frequency_before = rig.stored(band, ParametricEqSetting::frequency);
    const bool on_before = rig.stored(band, ParametricEqSetting::on) >= 0.5;

    const Gesture drag = Gesture::start();
    CHECK(rig.chain.set_band(rig.target, rig.eq, band, 800.0, 3.0, 1.0, drag).empty());
    CHECK(rig.chain.set_band(rig.target, rig.eq, band, 1200.0, 6.0, 2.0, drag).empty());
    CHECK(rig.stored(band, ParametricEqSetting::on) == 1.0);
    CHECK_THAT(rig.stored(band, ParametricEqSetting::frequency), WithinAbs(1200.0, 1e-9));
    CHECK_THAT(rig.stored(band, ParametricEqSetting::gain), WithinAbs(6.0, 1e-9));
    CHECK_THAT(rig.stored(band, ParametricEqSetting::q), WithinAbs(2.0, 1e-9));
    CHECK(rig.session.history().undo_name() == "Change Band 3");
    REQUIRE(rig.session.undo());
    CHECK_THAT(rig.stored(band, ParametricEqSetting::frequency),
               WithinAbs(frequency_before, 1e-9));
    CHECK((rig.stored(band, ParametricEqSetting::on) >= 0.5) == on_before);

    // Held to what each control covers.
    CHECK(rig.chain.set_band(rig.target, rig.eq, band, 1e9, 1e9, 1e9).empty());
    CHECK(rig.stored(band, ParametricEqSetting::frequency) <= 20000.0 + 1e-9);
    CHECK(rig.stored(band, ParametricEqSetting::gain) <= 18.0 + 1e-9);

    // A cut has no gain: dragging it up and down keeps the one it has.
    REQUIRE(rig.chain
                .set_effect_setting(rig.target, rig.eq,
                                    ParametricEqSetting::band(band, ParametricEqSetting::type),
                                    static_cast<double>(ParametricEqTypes::low_cut_24))
                .empty());
    const double gain = rig.stored(band, ParametricEqSetting::gain);
    CHECK(rig.chain.set_band(rig.target, rig.eq, band, 100.0, -9.0, 0.71).empty());
    CHECK(rig.stored(band, ParametricEqSetting::gain) == gain);
    CHECK_THAT(rig.stored(band, ParametricEqSetting::frequency), WithinAbs(100.0, 1e-9));

    CHECK_FALSE(rig.chain.set_band(rig.target, rig.eq, 8, 100.0, 0.0, 1.0).empty());
    CHECK_FALSE(rig.chain.set_band(rig.target, rig.eq, band, std::nan(""), 0.0, 1.0).empty());
    CHECK_FALSE(rig.chain
                    .set_band(rig.target, evenflow::engine::DeviceId{999}, band, 100.0, 0.0, 1.0)
                    .empty());
}

TEST_CASE("The parametric EQ's picture shows each band, their sum and the spectrum",
          "[app][PEQ-7][PEQ-5]")
{
    EqRig rig;
    // The third band is a bell.
    const std::size_t band = 2;
    REQUIRE(rig.chain.set_band(rig.target, rig.eq, band, 1000.0, 12.0, 1.0).empty());
    REQUIRE(rig.chain
                .set_effect_setting(rig.target, rig.eq, ParametricEqSetting::output, -3.0)
                .empty());

    auto picture = rig.picture();
    REQUIRE(picture.frequencies.size() == ChainModel::eq_picture_points);
    REQUIRE(picture.bands.size() == ParametricEqSetting::band_count);
    REQUIRE(picture.sum.size() == ChainModel::eq_picture_points);
    const auto& values =
        rig.session.project().tracks().at(0).device<evenflow::engine::EffectDevice>(rig.eq)->values;
    for (std::size_t n = 0; n < picture.frequencies.size(); n += 17) {
        const double hz = picture.frequencies[n];
        CHECK(picture.sum[n] == evenflow::engine::parametric_eq_db(values, hz));
        CHECK(picture.bands[band][n] == evenflow::engine::parametric_eq_band_db(values, band, hz));
    }
    CHECK_THAT(level_near(picture.frequencies, picture.bands[band], 1000.0), WithinAbs(12.0, 0.3));
    CHECK_THAT(level_near(picture.frequencies, picture.sum, 1000.0), WithinAbs(9.0, 0.3));
    // Before any sound, the spectrum is silent.
    CHECK(picture.spectrum_of == EffectSignal::output);
    REQUIRE(picture.spectrum.size() == ChainModel::eq_picture_points);
    CHECK(std::ranges::all_of(picture.spectrum,
                              [](double level) { return level == spectrum_floor_db; }));

    // A sine at 1 kHz, half of full scale, comes out 9 dB louder.
    TempFolder media;
    const auto side = sine(1000.0, 0.5, 48000);
    const auto file = media.write("tone.wav", float_wav_file(48000, {side, side}));
    const evenflow::engine::TrackId track = rig.session.project().tracks().at(0).id;
    const auto clip = rig.session.project().import_audio_clip(track, 0, file).id;
    rig.session.project().set_launch_quantization(LaunchQuantization::none());
    OfflineRenderer renderer(rig.engine, AudioFormat{.sample_rate = 48000.0,
                                                     .max_block_frames = 64,
                                                     .output_channels = 2});
    rig.engine.update(rig.session.project());
    REQUIRE(rig.engine.launch_clip(track, clip));
    for (int n = 0; n < 80; ++n) {
        (void)renderer.render(128);
    }
    picture = rig.picture();
    CHECK_THAT(level_near(picture.frequencies, picture.spectrum, 1000.0), WithinAbs(2.98, 1.6));
    CHECK(level_near(picture.frequencies, picture.spectrum, 100.0) < -40.0);

    // Before the EQ, it is as it was.
    CHECK(rig.chain.show_spectrum_of(rig.target, rig.eq, EffectSignal::input).empty());
    (void)renderer.render(128);
    picture = rig.picture();
    CHECK(picture.spectrum_of == EffectSignal::input);
    CHECK_THAT(level_near(picture.frequencies, picture.spectrum, 1000.0), WithinAbs(-6.02, 1.6));

    // With no new sound it falls away.
    REQUIRE(rig.engine.stop_track(track));
    for (int n = 0; n < 80; ++n) {
        (void)renderer.render(128);
    }
    (void)rig.picture();
    const double was = level_near(picture.frequencies, rig.picture().spectrum, 1000.0);
    const double now = level_near(picture.frequencies, rig.picture().spectrum, 1000.0);
    CHECK(now < was);

    CHECK_FALSE(rig.chain.show_spectrum_of(rig.target, evenflow::engine::DeviceId{999}, EffectSignal::input)
                    .empty());
}

TEST_CASE("Listen on a parametric EQ band is one band at a time and no undo step",
          "[app][PEQ-8]")
{
    EqRig rig;
    const auto steps = rig.session.history().undo_name();
    CHECK_FALSE(rig.picture().listening);
    CHECK(rig.chain.listen_to_band(rig.target, rig.eq, 3).empty());
    CHECK(rig.picture().listening == 3);
    CHECK(rig.chain.listen_to_band(rig.target, rig.eq, 5).empty());
    CHECK(rig.picture().listening == 5);
    CHECK(rig.session.history().undo_name() == steps);
    CHECK(rig.chain.listen_to_band(rig.target, rig.eq, std::nullopt).empty());
    CHECK_FALSE(rig.picture().listening);

    CHECK_FALSE(rig.chain.listen_to_band(rig.target, rig.eq, 8).empty());
    CHECK_FALSE(
        rig.chain.listen_to_band(rig.target, evenflow::engine::DeviceId{999}, 1).empty());
}
