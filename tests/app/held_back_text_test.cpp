// SPDX-License-Identifier: AGPL-3.0-or-later

// What a strip says holds a track back that is played live (LAT-8).

#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/app/held_back_text.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace evenflow::engine;
using evenflow::app::held_back_in_all;
using evenflow::app::held_back_text;
using evenflow::test::set_hardware_inputs;

TEST_CASE("A strip says what holds a live track back", "[app][LAT-8]")
{
    evenflow::test::TempFolder folder;
    Project project{folder.path()};
    const TrackId live = project.add_audio_track("Voice");
    project.set_hardware_input(live, "Mic");
    project.set_input_monitor(live, InputMonitor::on);
    const TrackId effect = project.add_return("Reverb");
    project.set_send_level(live, effect, 0.0);
    Engine engine;
    engine.prepare({.sample_rate = 48000.0,
                    .max_block_frames = 64,
                    .input_channels = 1,
                    .output_channels = 2});
    set_hardware_inputs(engine, {{.name = "Mic", .left = 0, .right = {}}});
    engine.update(project);
    CHECK(held_back_text(engine, project, live).empty());

    const auto look_ahead = [&project](TrackId on, double choice) {
        const DeviceId device =
            project.add_device(on, EffectDevice::of(EffectKind::compressor));
        project.set_effect_setting(on, device, CompressorSetting::look_ahead,
                                   choice);
    };
    look_ahead(effect, static_cast<double>(LookAheadChoice::ten_ms));
    engine.update(project);
    CHECK(held_back_text(engine, project, live) == "+10 ms by Reverb");
    look_ahead(main_track, static_cast<double>(LookAheadChoice::five_ms));
    engine.update(project);
    CHECK(held_back_text(engine, project, live) == "+10 ms by Reverb, +5.0 ms by Main");
    CHECK(held_back_in_all(engine, live) == "+15 ms");
    project.set_input_monitor(live, InputMonitor::off);
    engine.update(project);
    CHECK(held_back_text(engine, project, live).empty());
}
