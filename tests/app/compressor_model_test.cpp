// SPDX-License-Identifier: AGPL-3.0-or-later

// The compressor's readings in the chain model (CMP-7): polled from the
// engine, and kept as the last seconds of history.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <vector>

using namespace evenflow::app;
using evenflow::engine::AudioFormat;
using evenflow::engine::CompressorSetting;
using evenflow::engine::EffectDevice;
using evenflow::engine::EffectKind;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LookAheadChoice;
using evenflow::engine::OfflineRenderer;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using Catch::Approx;

TEST_CASE("A compressor's readings reach the chain model and keep their history",
          "[app][CMP-7][FX-2][CMP-1][CMP-5]")
{
    TempFolder scratch;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};

    session.grid().select_track(0);
    const ChainModel::Target target = chain.view().target;
    REQUIRE(chain.add_effect(target, EffectKind::compressor).empty());
    const auto added = chain.view().effects.at(0);
    const auto device = added.id;
    REQUIRE(added.settings.size() >= evenflow::engine::CompressorSetting::count);
    const auto& look_ahead = added.settings[CompressorSetting::look_ahead];
    CHECK_FALSE(look_ahead.modulatable);
    CHECK(added.settings[CompressorSetting::ratio].control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(added.settings[CompressorSetting::attack].control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(added.settings[CompressorSetting::release].control.curve
          == ControlSpec::Curve::logarithmic);
    CHECK(added.settings[CompressorSetting::ratio].control.unit == ":1");
    CHECK(chain.set_effect_setting(target, device, CompressorSetting::threshold, -20.0)
              .empty());
    CHECK(chain.set_effect_setting(target, device, CompressorSetting::ratio, 4.0).empty());
    CHECK(chain.set_effect_setting(target, device, CompressorSetting::knee, 0.0).empty());
    CHECK(chain.set_effect_setting(target, device, CompressorSetting::attack, 0.05).empty());
    CHECK(chain.set_effect_setting(target, device, CompressorSetting::release, 50.0).empty());

    TempFolder media;
    const std::vector<float> side(48000, 0.5f);
    const auto file = media.write("tone.wav", float_wav_file(48000, {side, side}));
    const evenflow::engine::TrackId track = session.project().tracks().at(0).id;
    const auto clip = session.project().import_audio_clip(track, 0, file).id;
    session.project().set_launch_quantization(LaunchQuantization::none());
    OfflineRenderer renderer(engine, AudioFormat{.sample_rate = 48000.0,
                                                 .max_block_frames = 64,
                                                 .output_channels = 2});
    engine.update(session.project());
    REQUIRE(engine.launch_clip(track, clip));

    // Before the audio plays the history holds silence.
    auto view = chain.view();
    REQUIRE(view.effects.at(0).compressor);
    CHECK(view.effects.at(0).compressor->history.size()
          == ChainModel::compressor_history_length);
    CHECK(view.effects.at(0).compressor->history.back() == 0.0);

    // Poll it as the chain view does, with audio running.
    for (int n = 0; n < 32; ++n) {
        (void)renderer.render(128);
        view = chain.view();
    }
    const auto& readings = *view.effects.at(0).compressor;
    CHECK_THAT(readings.input_db, Catch::Matchers::WithinAbs(-6.0206, 0.05));
    CHECK_THAT(readings.reduction_db, Catch::Matchers::WithinAbs(10.485, 0.5));
    CHECK(readings.history.size() == ChainModel::compressor_history_length);
    // The oldest readings have rolled out of the ring.
    CHECK(readings.history.front() > 0.0);
    CHECK(readings.history.back() > 0.0);

    // Changing Look Ahead needs a new graph, and compensates the new latency.
    CHECK(chain.set_effect_setting(target, device, CompressorSetting::look_ahead,
                                   static_cast<double>(LookAheadChoice::five_ms))
              .empty());
    CHECK(engine.compensated_latency() == 240);
}
