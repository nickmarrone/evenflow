// SPDX-License-Identifier: AGPL-3.0-or-later

// What the lower area shows of a track in Perform (UI-103, UI-104, PRJ-43). How the controls
// chosen are kept with the Project is in tests/engine/perform_controls_test.cpp, and the
// window in tests/ui/perform_test.cpp.

#include <evenflow/app/perform_model.hpp>

#include "plugin_test_support.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/loopback_device.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using Catch::Approx;
using evenflow::test::TempFolder;

namespace {

struct Rig {
    TempFolder scratch;
    engine::Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    ModulationModel modulation{session, engine};
    MixerModel mixer{session.editor(), engine};
    PerformModel perform{session, engine, mixer, chain, modulation};

    Rig() { session.grid().select_track(0); }
    engine::Project& project() { return session.project(); }
    engine::TrackId track() { return project().tracks().front().id; }
    engine::DeviceId add(engine::EffectKind kind)
    {
        REQUIRE(chain.add_effect(chain.view().target, kind).empty());
        return chain.view().effects.back().id;
    }
    std::vector<std::string> names() const
    {
        std::vector<std::string> names;
        for (const PerformModel::Control& control : perform.controls()) {
            names.push_back(control.name);
        }
        return names;
    }
};

} // namespace

TEST_CASE("Controls has the Macros of the first Stack, then those chosen, in their order",
          "[app][UI-103][PRJ-43]")
{
    Rig rig;
    CHECK(rig.perform.controls().empty());
    const engine::DeviceId delay = rig.add(engine::EffectKind::delay);
    const engine::EffectSettingDestination feedback{delay, engine::DelaySetting::feedback};
    const engine::TrackVolumeDestination volume{rig.track()};

    CHECK(rig.perform.choice(volume).offered);
    CHECK_FALSE(rig.perform.choice(volume).shown);
    CHECK(rig.perform.show_in_perform(volume, true).empty());
    CHECK(rig.perform.show_in_perform(feedback, true).empty());
    CHECK(rig.perform.choice(volume).shown);
    REQUIRE(rig.names() == std::vector<std::string>{"Volume", "Feedback"});

    REQUIRE(rig.chain.add_effect_stack(rig.chain.view().target).empty());
    std::vector<std::string> names = rig.names();
    REQUIRE(names.size() == 10);
    CHECK(names[0] == "Macro 1");
    CHECK(names[7] == "Macro 8");
    CHECK(names[8] == "Volume");
    CHECK(rig.perform.controls()[0].macro);

    // Another track has its own, and each change is an undo step.
    rig.project().add_audio_track("Second");
    rig.session.grid().select_track(1);
    CHECK(rig.perform.controls().empty());
    rig.session.grid().select_track(0);
    CHECK(rig.perform.show_in_perform(volume, false).empty());
    CHECK(rig.names().size() == 9);
    REQUIRE(rig.session.editor().undo());
    CHECK(rig.names().size() == 10);
}

TEST_CASE("A control in Perform is the one elsewhere, set in the units it shows",
          "[app][UI-103]")
{
    Rig rig;
    const engine::DeviceId delay = rig.add(engine::EffectKind::delay);
    const engine::TrackId to = rig.project().add_return("Hall");
    rig.project().set_send_level(rig.track(), to, -6.0);
    const engine::ModulatorId lfo = rig.project().add_lfo(rig.track());
    const std::vector<engine::ModulationDestination> all{
        engine::TrackVolumeDestination{rig.track()},
        engine::TrackPanDestination{rig.track()},
        engine::TrackMuteDestination{rig.track()},
        engine::SendLevelDestination{rig.track(), to},
        engine::EffectSettingDestination{delay, engine::DelaySetting::feedback},
        engine::EffectSettingDestination{delay, engine::DelaySetting::freeze},
        engine::ModulatorSettingDestination{lfo, engine::LfoSetting::rate},
        engine::ModulatorSettingDestination{lfo, engine::ModulatorSetting::level},
    };
    for (const engine::ModulationDestination& each : all) {
        REQUIRE(rig.perform.show_in_perform(each, true).empty());
    }
    REQUIRE(rig.perform.controls().size() == all.size());
    for (std::size_t n = 0; n < all.size(); ++n) {
        const PerformModel::Control control = rig.perform.controls()[n];
        INFO(control.name);
        // A quarter down from the top: something each can be.
        const double value = control.is_switch
                                 ? 1.0
                                 : control.control.max
                                       - (control.control.max - control.control.min) / 4.0;
        CHECK(rig.perform.set(all[n], value).empty());
        CHECK(rig.perform.controls()[n].value == Approx(value));
        CHECK_FALSE(control.full_name.empty());
    }
    CHECK(rig.project().tracks()[0].mixer.mute);
    CHECK(rig.project().tracks()[0].mixer.volume_db == Approx(rig.perform.controls()[0].value));
    CHECK(rig.perform.controls()[2].is_switch);
    CHECK(rig.perform.controls()[5].is_switch);

    // Lock leaves them, and holds back choosing them (UI-111).
    rig.session.edit_lock().set(true);
    CHECK(rig.perform.set(all[4], 12.0).empty());
    CHECK(rig.perform.controls()[4].value == Approx(12.0));
    CHECK(rig.perform.show_in_perform(all[4], false).empty());
    CHECK(rig.perform.controls().size() == all.size());
}

TEST_CASE("What is in a Stack, a CV level and a strength are set in Perform too",
          "[app][UI-103][PRJ-43]")
{
    Rig rig;
    REQUIRE(rig.chain.add_effect_stack(rig.chain.view().target).empty());
    const engine::DeviceId stack = rig.chain.view().stack->id;
    const engine::LayerId layer = rig.chain.view().stack->layers.front().id;
    rig.chain.show_layer({});
    REQUIRE(rig.chain.add_cv_level_device(rig.chain.view().target).empty());
    const engine::DeviceId level = rig.chain.view().cv_devices.front().id;
    const engine::ModulatorId lfo = rig.project().add_lfo(rig.track());
    const engine::AmountId amount =
        rig.project().add_offset(lfo, engine::TrackVolumeDestination{rig.track()}, 0.5);
    const std::vector<std::pair<engine::ModulationDestination, double>> all{
        {engine::LayerSettingDestination{layer, engine::LayerSetting::volume}, -12.0},
        {engine::LayerSettingDestination{layer, engine::LayerSetting::pan}, -50.0},
        {engine::LayerSettingDestination{layer, engine::LayerSetting::mute}, 1.0},
        {engine::LayerSelectorDestination{stack}, 64.0},
        {engine::CvLevelDestination{level}, 2.5},
        {engine::AmountDestination{amount}, -25.0},
    };
    for (const auto& [each, value] : all) {
        REQUIRE(rig.perform.show_in_perform(each, true).empty());
        CHECK(rig.perform.set(each, value).empty());
    }
    const std::vector<PerformModel::Control> controls = rig.perform.controls();
    REQUIRE(controls.size() == 8 + all.size()); // after the Macros
    for (std::size_t n = 0; n < all.size(); ++n) {
        INFO(controls[8 + n].name);
        CHECK(controls[8 + n].value == Approx(all[n].second));
    }
    CHECK(rig.chain.view().cv_devices.front().level_volts == Approx(2.5));

    CHECK(rig.perform.set(controls[0].destination, 30.0).empty());
    CHECK(rig.perform.controls()[0].value == Approx(30.0));
    CHECK(rig.modulation.macros_of(rig.track(), stack).front().value == Approx(30.0));

    // Where it cannot be set any more, it says so.
    rig.project().remove_amount(amount);
    CHECK_FALSE(rig.perform.set(engine::AmountDestination{amount}, 1.0).empty());
    CHECK(rig.perform.controls().size() == 8 + all.size() - 1);
}

TEST_CASE("A rate that is set in Perform is the one the LFO goes by", "[app][UI-103]")
{
    Rig rig;
    const engine::ModulatorId lfo = rig.project().add_lfo(rig.track());
    engine::Modulator synced = rig.project().modulator(lfo);
    synced.lfo()->synced = true;
    rig.project().set_modulator(synced);

    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::rate, 3.0).empty());
    CHECK_FALSE(rig.project().modulator(lfo).lfo()->synced);
    CHECK(rig.project().modulator(lfo).lfo()->rate_hz == Approx(3.0));
    REQUIRE(rig.modulation.set_setting(lfo, engine::LfoSetting::cycle, 4.0).empty());
    CHECK(rig.project().modulator(lfo).lfo()->synced);
    CHECK_FALSE(rig.modulation.set_setting(lfo, 999, 1.0).empty());
}

TEST_CASE("A track shows sixteen controls in Perform, and says when it is full",
          "[app][PRJ-43]")
{
    Rig rig;
    const engine::DeviceId reverb = rig.add(engine::EffectKind::parametric_eq);
    for (std::size_t n = 0; n < engine::Project::max_perform_controls; ++n) {
        REQUIRE(
            rig.perform.show_in_perform(engine::EffectSettingDestination{reverb, n}, true).empty());
    }
    const engine::TrackPanDestination pan{rig.track()};
    CHECK_FALSE(rig.perform.choice(pan).why_not.empty());
    CHECK(rig.perform.show_in_perform(pan, true)
          == "A track can show 16 controls in Perform.");
    CHECK(rig.perform.controls().size() == 16);
}

TEST_CASE("Devices has the switch, Freeze and Clear that each Device has", "[app][UI-104]")
{
    Rig rig;
    const engine::DeviceId utility = rig.add(engine::EffectKind::utility);
    const engine::DeviceId reverb = rig.add(engine::EffectKind::reverb);
    REQUIRE(rig.chain.add_effect_stack(rig.chain.view().target).empty());

    std::vector<PerformModel::DeviceTile> tiles = rig.perform.devices();
    REQUIRE(tiles.size() == 3);
    CHECK(tiles[0].name == "Utility");
    CHECK(tiles[0].on == true);
    CHECK_FALSE(tiles[0].frozen);
    CHECK(tiles[0].holds_sound);
    CHECK(tiles[1].frozen == false);
    CHECK(tiles[2].name == "Effect Stack");

    CHECK(rig.perform.set_device_on(utility, false).empty());
    CHECK(rig.perform.set_frozen(reverb, true).empty());
    CHECK_FALSE(rig.perform.set_frozen(utility, true).empty());
    CHECK(rig.perform.set_device_on(tiles[2].id, false).empty());
    tiles = rig.perform.devices();
    CHECK(tiles[0].on == false);
    CHECK(tiles[1].frozen == true);
    CHECK(tiles[2].on == false);

    CHECK(rig.perform.clear_sound(reverb).empty());
    CHECK(rig.perform.clear_sound().empty());
    CHECK(rig.perform.track()->name == rig.project().tracks()[0].name);
}

TEST_CASE("What a knob turns is the control's own value, and a turn is one undo step",
          "[app][MAP-5][TEST-26]")
{
    using namespace std::chrono_literals;
    Rig rig;
    const engine::DeviceId delay = rig.add(engine::EffectKind::delay);
    const engine::EffectSettingDestination feedback{delay, engine::DelaySetting::feedback};
    const engine::TrackVolumeDestination volume{rig.track()};
    rig.session.editor().edit("Map", [&] {
        rig.project().add_controller_mapping({.port = "Desk",
                                              .control = {.number = 21},
                                              .destination = volume,
                                              .minimum = -60.0,
                                              .maximum = 0.0,
                                              .pick_up = engine::PickUpMode::jump});
        rig.project().add_controller_mapping({.port = "Desk",
                                              .control = {.number = 22},
                                              .destination = feedback,
                                              .minimum = 0.0,
                                              .maximum = 50.0,
                                              .pick_up = engine::PickUpMode::jump});
    });
    engine::LoopbackDevice device(rig.engine, engine::AudioFormat{.sample_rate = 48'000.0,
                                                                  .max_block_frames = 64,
                                                                  .input_channels = 0,
                                                                  .output_channels = 2,
                                                                  .midi_input_ports = 1});
    evenflow::test::set_midi_inputs(rig.engine, {{.name = "Desk", .remote = true}});
    rig.engine.update(rig.project());
    const std::size_t steps = rig.session.editor().history().position();
    std::chrono::steady_clock::time_point now{};
    const auto turn = [&](std::uint8_t knob, std::uint8_t to) {
        device.send_midi(0, device.frames_run(), engine::MidiMessage::control_change(0, knob, to));
        device.step(512);
        now += 30ms;
        rig.perform.follow_controllers(now);
    };
    turn(21, 0);
    CHECK(rig.project().tracks().front().mixer.volume_db == Approx(-60.0));
    turn(21, 64);
    CHECK(rig.project().tracks().front().mixer.volume_db > -60.0);
    CHECK(rig.project().tracks().front().mixer.volume_db < 0.0);
    CHECK(rig.session.editor().history().position() == steps + 1);
    now += 2s;
    turn(22, 127);
    CHECK(rig.project().tracks().front().device<engine::EffectDevice>(delay)->values[
              engine::DelaySetting::feedback]
          == Approx(50.0));
    CHECK(rig.session.editor().history().position() == steps + 2);

    rig.session.editor().undo();
    CHECK(rig.project().tracks().front().mixer.volume_db < 0.0);
    rig.session.editor().undo();
    CHECK(rig.project().tracks().front().mixer.volume_db == Approx(0.0));
    CHECK(rig.session.editor().history().position() == steps);
    device.stop();
}
