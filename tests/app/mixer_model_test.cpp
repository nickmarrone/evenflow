// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"
#include "../support/device.hpp"

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <stdexcept>
#include <vector>

using Catch::Approx;
using evenflow::app::ControlModel;
using evenflow::app::MixerModel;
using evenflow::app::ProjectEditor;
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::test::set_track_group;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::set_hardware_inputs;
using evenflow::test::set_outputs;

namespace {

constexpr double inf = std::numeric_limits<double>::infinity();
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

struct App {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 2};
    Engine engine;
    App()
    {
        project.set_launch_quantization(evenflow::engine::LaunchQuantization::none());
        (void)project.add_audio_track("Audio 1");
        (void)project.add_audio_track("Audio 2");
    }
};

} // namespace

TEST_CASE("The mixer shows a strip for each track, and Main", "[app][UI-1][MIX-7]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    const MixerModel mixer(editor, app.engine);
    REQUIRE(mixer.track_count() == 2);
    const auto strip = mixer.strip(1);
    CHECK(strip.name == "Audio 2");
    CHECK(strip.volume_db == 0.0);
    CHECK(strip.pan == 0.0);
    CHECK_FALSE(strip.mute);
    CHECK_FALSE(strip.solo);
    CHECK(mixer.main_volume_db() == 0.0);
    CHECK_THROWS_AS((void)mixer.strip(2), std::out_of_range);
}

TEST_CASE("The mixer's controls change the Project's strips", "[app][MIX-1][MIX-2][MIX-3]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    mixer.set_volume_db(0, -9.0);
    mixer.set_pan(0, 0.5);
    mixer.set_mute(1, true);
    mixer.set_main_volume_db(-2.0);

    CHECK(app.project.tracks()[0].mixer.volume_db == -9.0);
    CHECK(app.project.tracks()[0].mixer.pan == 0.5);
    CHECK(app.project.tracks()[1].mixer.mute);
    CHECK(app.project.main_volume_db() == -2.0);
    CHECK(mixer.strip(0).volume_db == -9.0);
    CHECK(mixer.main_volume_db() == -2.0);
    CHECK_THROWS_AS(mixer.set_volume_db(5, 0.0), std::out_of_range);
}

TEST_CASE("Solo is exclusive, and adds with the modifier", "[app][MIX-4]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    mixer.toggle_solo(0, false);
    CHECK(mixer.strip(0).solo);
    mixer.toggle_solo(1, false);
    CHECK_FALSE(mixer.strip(0).solo);
    CHECK(mixer.strip(1).solo);
    mixer.toggle_solo(0, true);
    CHECK(mixer.strip(0).solo);
    CHECK(mixer.strip(1).solo);
    // The button toggles: pressed on a soloed track, it un-soloes it and
    // leaves the others as they are.
    mixer.toggle_solo(1, false);
    CHECK_FALSE(mixer.strip(1).solo);
    CHECK(mixer.strip(0).solo);
}

TEST_CASE("A Return is made solo safe, and no other track", "[app][MIX-13]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    (void)app.project.add_return("Room");
    REQUIRE(mixer.track_count() == 3);
    CHECK_FALSE(mixer.strip(0).solo_safe.has_value());
    CHECK(mixer.strip(2).solo_safe == false);
    mixer.toggle_solo_safe(2);
    CHECK(mixer.strip(2).solo_safe == true);
    CHECK_FALSE(mixer.strip(2).solo);
    CHECK(editor.history().undo_name() == "Make Return Solo Safe");
    mixer.toggle_solo_safe(2);
    CHECK(mixer.strip(2).solo_safe == false);
    CHECK(editor.history().undo_name() == "Make Return Not Solo Safe");
    CHECK_THROWS_AS(mixer.toggle_solo_safe(0), std::invalid_argument);
}

TEST_CASE("The volume control runs from -inf dB to +6 dB and resets to 0 dB",
          "[app][UI-21][MIX-1]")
{
    ControlModel volume(MixerModel::volume_control());
    CHECK(volume.value() == 0.0);
    CHECK(volume.spec().max == 6.0);
    CHECK(volume.spec().unit == "dB");

    // The bottom of the control is silence.
    volume.set_value(-1000.0);
    CHECK(volume.display() == "-inf dB");
    CHECK(MixerModel::volume_from_control(volume.value()) == -inf);
    CHECK(MixerModel::volume_from_control(-12.0) == -12.0);
    CHECK(MixerModel::control_from_volume(-inf) == volume.spec().min);
    CHECK(MixerModel::control_from_volume(-3.0) == -3.0);
    volume.reset();
    REQUIRE(volume.set_text("-inf"));
    CHECK(MixerModel::volume_from_control(volume.value()) == -inf);
    volume.reset();
    CHECK(volume.is_default());
}

TEST_CASE("The pan control goes from 100% left to 100% right and resets to the centre",
          "[app][UI-21][MIX-2]")
{
    ControlModel pan(MixerModel::pan_control());
    CHECK(pan.value() == 0.0);
    CHECK(pan.spec().min == -100.0);
    CHECK(pan.spec().max == 100.0);
    CHECK(MixerModel::pan_from_control(50.0) == Approx(0.5));
    CHECK(MixerModel::control_from_pan(-1.0) == -100.0);
    pan.set_value(30.0);
    pan.reset();
    CHECK(pan.is_default());
}

TEST_CASE("A fader move reaches the running engine without a new graph", "[app][MIX-1]")
{
    App app;
    const std::vector<float> samples(48000, 0.5f);
    const auto file = app.sources.write("level.wav", float_wav_file(48000, {samples}));
    const auto track = app.project.tracks()[0].id;
    const auto clip = app.project.import_audio_clip(track, 0, file).id;
    app.engine.update(app.project);
    OfflineRenderer renderer(app.engine, stereo);
    REQUIRE(app.engine.launch_clip(track, clip));
    (void)renderer.render(100);

    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    mixer.set_volume_db(0, MixerModel::volume_from_control(-1000.0)); // silence
    (void)renderer.render(1000);
    const auto silent = renderer.render(64);
    CHECK(silent[0].back() == 0.0f);

    mixer.set_volume_db(0, 0.0);
    (void)renderer.render(1000);
    // Back at 0 dB, and 3 dB down at the centre (MIX-2).
    CHECK(renderer.render(64)[0].back()
          == static_cast<float>(0.5 * evenflow::engine::pan_gains(0.0).left));
}

TEST_CASE("A strip is found again by its track's id when tracks are added, moved and removed",
          "[app][UI-1][GRID-6]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    const auto ids = mixer.track_ids();
    REQUIRE(ids.size() == 2);
    const auto added = app.project.add_midi_track("Keys");
    app.project.move_track(added, 0);
    CHECK(mixer.track_count() == 3);
    CHECK(mixer.track_position(added) == 0);
    CHECK(mixer.track_position(ids[0]) == 1);
    CHECK(mixer.track_ids().size() == 3);
    app.project.remove_track(ids[0]);
    CHECK_FALSE(mixer.track_position(ids[0]));
    CHECK(mixer.track_position(ids[1]) == 1);
}

TEST_CASE("A strip has a Send to each Return, with its level and its place",
          "[app][SEND-2][SEND-3][SEND-4][UI-31]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    CHECK(mixer.strip(0).sends.empty());
    const auto room = app.project.add_return("Room");
    const auto echo = app.project.add_return("Echo");
    REQUIRE(mixer.track_count() == 4);
    for (std::size_t track = 0; track < mixer.track_count(); ++track) {
        const auto sends = mixer.strip(track).sends;
        REQUIRE(sends.size() == 2);
        CHECK(sends[0].to == room);
        CHECK(sends[0].name == "Room");
        CHECK(sends[0].level_db == -inf);
        CHECK_FALSE(sends[0].pre_fader);
        CHECK_FALSE(sends[0].modulation.modulated);
        CHECK_FALSE(sends[0].modulation.driven);
        CHECK_FALSE(sends[0].modulation.now);
        CHECK(sends[1].name == "Echo");
    }

    mixer.set_send_level(0, echo, -12.0);
    CHECK(editor.history().undo_name() == "Change Send");
    mixer.set_send_pre_fader(0, echo, true);
    CHECK(editor.history().undo_name() == "Make Send Pre-Fader");
    CHECK(app.project.send(app.project.tracks()[0].id, echo).level_db == -12.0);
    CHECK(mixer.strip(0).sends[1].level_db == -12.0);
    CHECK(mixer.strip(0).sends[1].pre_fader);
    CHECK(mixer.strip(0).sends[0].level_db == -inf);
    CHECK(mixer.strip(1).sends[1].level_db == -inf);
    mixer.set_send_pre_fader(0, echo, false);
    CHECK(editor.history().undo_name() == "Make Send Post-Fader");
    mixer.set_send_level(0, echo, 5.0);
    CHECK(mixer.strip(0).sends[1].level_db == 0.0);
    // To a track that is no Return.
    CHECK_THROWS_AS(mixer.set_send_level(0, app.project.tracks()[1].id, 0.0), std::out_of_range);
}

TEST_CASE("A Send's control runs from -inf dB to 0 dB, and resets to -inf dB",
          "[app][UI-21][SEND-3]")
{
    ControlModel level(MixerModel::send_control());
    CHECK(level.display() == "-inf dB");
    CHECK(MixerModel::volume_from_control(level.value()) == -inf);
    level.set_value(20.0);
    CHECK(level.display() == "0.0 dB");
    level.reset();
    CHECK(level.display() == "-inf dB");
}

TEST_CASE("A strip shows its track's colour", "[app][UI-1][GRID-6]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    CHECK_FALSE(mixer.strip(0).colour);
    app.project.set_track_colour(app.project.tracks()[0].id, evenflow::engine::Colour{70, 110, 210});
    CHECK(mixer.strip(0).colour == evenflow::engine::Colour{70, 110, 210});
}

TEST_CASE("A strip chooses where its track's audio goes", "[app][TRK-20][TRK-22][UI-31]")
{
    using evenflow::engine::AudioOutput;
    using evenflow::engine::HardwareOutput;
    App app;
    const std::vector<HardwareOutput> outputs{{.name = "Out 3/4", .left = 2, .right = 3},
                                              {.name = "Out 5", .left = 4, .right = {}}};
    set_outputs(app.engine, {}, {}, outputs);
    const std::vector<float> samples(48000, 0.5f);
    const auto file = app.sources.write("level.wav", float_wav_file(48000, {samples}));
    const auto track = app.project.tracks()[0].id;
    const auto clip = app.project.import_audio_clip(track, 0, file).id;
    app.engine.update(app.project);
    const AudioFormat six{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 6};
    OfflineRenderer renderer(app.engine, six);
    REQUIRE(app.engine.launch_clip(track, clip));

    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    MixerModel::OutputView output = mixer.strip(0).output;
    CHECK(output.chosen == AudioOutput{});
    CHECK(output.group.empty());
    CHECK(output.hardware == std::vector<std::string>{"Out 3/4", "Out 5"});
    CHECK(output.found);

    // The engine plays it there at once.
    mixer.set_output(0, AudioOutput::to_hardware("Out 5"));
    CHECK(app.project.tracks()[0].audio_output == AudioOutput::to_hardware("Out 5"));
    CHECK(editor.history().undo_name() == "Change Output");
    (void)renderer.render(4800);
    const auto played = renderer.render(64);
    CHECK(played[0].back() == 0.0f);
    // Both sides of a centred track, at -6 dB (TRK-21).
    CHECK(played[4].back() == Approx(0.5 * evenflow::engine::pan_gains(0.0).left));

    // Gone from the device, it is shown as missing, and kept.
    set_outputs(app.engine, {}, {}, {outputs[0]});
    output = mixer.strip(0).output;
    CHECK(output.chosen == AudioOutput::to_hardware("Out 5"));
    CHECK(output.hardware == std::vector<std::string>{"Out 3/4"});
    CHECK_FALSE(output.found);

    // In a Group, the default is the Group.
    const auto group = app.project.add_group("Drums");
    set_track_group(app.project, track, group);
    const std::size_t at = mixer.track_position(track).value();
    mixer.set_output(at, {});
    CHECK(mixer.strip(at).output.group == "Drums");
    CHECK(mixer.strip(at).output.found);
}

TEST_CASE("An Audio Track's strip chooses its input, where it taps it and whether it is heard",
          "[app][TRK-23][TRK-24][TRK-25][TRK-33][UI-31]")
{
    using evenflow::engine::InputMonitor;
    using evenflow::engine::TapPoint;
    App app;
    app.project.remove_track(app.project.tracks()[1].id);
    const auto source = app.project.tracks()[0].id;
    const auto taker = app.project.add_audio_track("Taker");
    const auto midi = app.project.add_midi_track("Keys");
    app.engine.update(app.project);
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    const std::size_t at = mixer.track_position(taker).value();

    CHECK_FALSE(mixer.strip(mixer.track_position(midi).value()).input);
    REQUIRE(mixer.strip(at).input);
    CHECK_FALSE(mixer.strip(at).input->chosen.track);
    CHECK(mixer.strip(at).input->from.empty());
    // It could take any other track.
    const auto offered = mixer.input_tracks(at);
    REQUIRE(offered.size() == 2);
    CHECK(offered[0].id == source);
    CHECK(offered[0].name == app.project.track(source).name);
    CHECK(offered[0].loop.empty());
    CHECK(offered[1].id == midi);

    mixer.set_input(at, source, TapPoint::before_effects);
    CHECK(mixer.strip(at).input->chosen.track == source);
    CHECK(mixer.strip(at).input->chosen.tap == TapPoint::before_effects);
    CHECK(mixer.strip(at).input->from == app.project.track(source).name);
    CHECK(editor.history().undo_name() == "Change Input");
    mixer.set_input_monitor(at, InputMonitor::off);
    CHECK(mixer.strip(at).input->chosen.monitor == InputMonitor::off);
    CHECK(editor.history().undo_name() == "Change Monitor");
    mixer.set_input_monitor(at, InputMonitor::on);
    CHECK(mixer.strip(at).input->chosen.monitor == InputMonitor::on);

    // A hardware input by its name, which stays while the device lacks it (TRK-32).
    CHECK(mixer.strip(at).input->hardware.empty());
    set_hardware_inputs(app.engine, {{.name = "Microphone", .left = 0, .right = {}}});
    CHECK(mixer.strip(at).input->hardware == std::vector<std::string>{"Microphone"});
    mixer.set_hardware_input(at, "Microphone");
    CHECK_FALSE(mixer.strip(at).input->chosen.track);
    CHECK(mixer.strip(at).input->from == "Microphone");
    CHECK(mixer.strip(at).input->found);
    CHECK(mixer.strip(at).input->chosen.monitor == InputMonitor::automatic);
    set_hardware_inputs(app.engine, {});
    CHECK(mixer.strip(at).input->from == "Microphone");
    CHECK_FALSE(mixer.strip(at).input->found);
    editor.undo();
    CHECK(mixer.strip(at).input->chosen.track == source);
    CHECK(mixer.strip(at).input->found);

    mixer.set_main_input(at); // TRK-33
    CHECK(mixer.strip(at).input->from == "Main");
    CHECK(mixer.strip(at).input->found);
    editor.undo();

    // One that went away while it was offered changes nothing.
    app.project.remove_track(midi);
    mixer.set_input(at, midi, TapPoint::after_effects);
    CHECK(mixer.strip(at).input->chosen.track == source);
}

TEST_CASE("What would close a loop is not offered, and says which", "[app][TRK-20][TRK-27]")
{
    using evenflow::engine::AudioOutput;
    using evenflow::engine::TapPoint;
    App app;
    app.project.remove_track(app.project.tracks()[1].id);
    const auto first = app.project.tracks()[0].id;
    app.project.rename_track(first, "One");
    const auto second = app.project.add_audio_track("Two");
    const auto third = app.project.add_audio_track("Three");
    const auto midi = app.project.add_midi_track("Keys");
    app.engine.update(app.project);
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    const auto at = [&mixer](auto track) { return mixer.track_position(track).value(); };

    // Only Audio Tracks take an output in, and not their own.
    const auto outputs = mixer.output_tracks(at(midi));
    REQUIRE(outputs.size() == 3);
    CHECK(outputs[0].name == "One");
    CHECK(mixer.output_tracks(at(first)).size() == 2);

    mixer.set_output(at(first), AudioOutput::to_track(second));
    CHECK(mixer.strip(at(first)).output.track == "Two");
    mixer.set_input(at(third), second, TapPoint::after_effects);

    const auto back = mixer.output_tracks(at(third));
    REQUIRE(back.size() == 2);
    CHECK(back[0].loop == "Three > One > Two > Three");
    CHECK(back[1].loop == "Three > Two > Three");
    const auto inputs = mixer.input_tracks(at(first));
    REQUIRE(inputs.size() == 3);
    CHECK(inputs[0].loop == "Two > One > Two");
    CHECK(inputs[1].loop == "Three > One > Two > Three");
    CHECK(inputs[2].loop.empty());

    // Chosen all the same, as from a list that is out of date, it changes nothing.
    mixer.set_output(at(third), AudioOutput::to_track(first));
    CHECK(app.project.track(third).audio_output == AudioOutput{});
    mixer.set_input(at(first), third, TapPoint::after_effects);
    CHECK_FALSE(app.project.track(first).audio_input.track);

    // A Group that goes into a track can close one with the default output.
    const auto group = app.project.add_group("Drums");
    app.project.set_track_output(second, AudioOutput::sends_only());
    set_track_group(app.project, second, group);
    CHECK(mixer.default_output_loop(at(second)).empty());
    app.project.set_track_output(group, AudioOutput::to_track(first));
    CHECK(mixer.default_output_loop(at(second)) == "Two > Drums > One > Two");
}

TEST_CASE("A strip sets its track's delay, in ms or in samples", "[app][TRK-30]")
{
    using evenflow::engine::TrackDelay;
    App app;
    app.engine.prepare(stereo);
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    CHECK(mixer.strip(0).delay == TrackDelay{});
    CHECK(mixer.delay_limit(TrackDelay::Unit::ms) == 500.0);
    // In samples, as far as 500 ms at the device's rate *(proposed)*.
    CHECK(mixer.delay_limit(TrackDelay::Unit::samples) == 24'000.0);

    mixer.set_delay(0, -12.5);
    CHECK(mixer.strip(0).delay == TrackDelay{.amount = -12.5, .unit = TrackDelay::Unit::ms});
    // Another unit keeps the time, at the device's rate.
    mixer.set_delay_unit(0, TrackDelay::Unit::samples);
    CHECK(mixer.strip(0).delay
          == TrackDelay{.amount = -600.0, .unit = TrackDelay::Unit::samples});
    mixer.set_delay(0, 30'000.0);
    CHECK(mixer.strip(0).delay.amount == 24'000.0);
    mixer.set_delay_unit(0, TrackDelay::Unit::ms);
    CHECK(mixer.strip(0).delay == TrackDelay{.amount = 500.0, .unit = TrackDelay::Unit::ms});
    // Each change is a step of its own to undo.
    REQUIRE(editor.undo());
    CHECK(mixer.strip(0).delay.unit == TrackDelay::Unit::samples);
}

TEST_CASE("Main's volume shows what modulates it, and is taken over from a Range",
          "[app][MIX-14][MOD-24]")
{
    App app;
    ProjectEditor editor(app.project, app.engine);
    MixerModel mixer(editor, app.engine);
    CHECK_FALSE(mixer.main_volume_modulation().any());
    const auto lfo = app.project.add_lfo(app.project.tracks()[0].id);
    const auto amount =
        app.project.add_offset(lfo, evenflow::engine::MainVolumeDestination{}, 0.25);
    CHECK(mixer.main_volume_modulation().modulated);
    mixer.set_main_volume_db(-3.0);
    CHECK(app.project.main_volume_db() == -3.0);
    app.project.set_amount_range(amount, -20.0, 0.0);
    CHECK(mixer.main_volume_modulation().driven);
    mixer.set_main_volume_db(-9.0); // by hand, which is no edit
    CHECK(app.project.main_volume_db() == -3.0);
}

TEST_CASE("All strips read at once are as each is by itself", "[app][MOD-6][AUT-10][MIX-7]")
{
    using namespace evenflow::engine;
    App app;
    Project& project = app.project;
    const TrackId first = project.tracks()[0].id;
    const TrackId second = project.tracks()[1].id;
    const TrackId notes = project.add_midi_track("Keys");
    const TrackId echo = project.add_return("Echo");
    const TrackId hall = project.add_return("Hall");
    // Of each kind of control one with something else that drives it.
    (void)project.add_offset(LaunchSource{first}, TrackVolumeDestination{first}, 0.5);
    (void)project.add_offset(LaunchSource{second}, TrackVolumeDestination{first}, 0.25);
    project.set_amount_range(
        project.add_offset(LaunchSource{first}, TrackPanDestination{second}, 0.5), -0.5, 0.5);
    (void)project.add_offset(LaunchSource{first}, TrackPanDestination{second}, 0.1);
    project.set_amount_range(
        project.add_offset(LaunchSource{second}, SendLevelDestination{notes, hall}, 0.5), -20.0,
        0.0);
    project.set_automation(TrackMuteDestination{notes}, {{.tick = 0, .value = 1.0}});
    project.set_automation(SendLevelDestination{first, echo}, {{.tick = 0, .value = -6.0}});
    project.set_automation(TrackVolumeDestination{echo}, {{.tick = 0, .value = -3.0}});
    project.set_automation(MainVolumeDestination{}, {{.tick = 0, .value = -3.0}});
    const ClipId clip = project.create_midi_clip(notes, 0).id;
    project.set_clip_automation(clip, TrackPanDestination{notes}, {{.tick = 0, .value = 0.5}});
    ProjectEditor editor(project, app.engine);
    const MixerModel mixer(editor, app.engine);
    app.engine.update(project);
    OfflineRenderer renderer(app.engine, stereo);
    REQUIRE(app.engine.launch_clip(notes, clip));
    app.engine.transport().play();
    (void)renderer.render(4800);
    app.engine.controllers().take_over(TrackVolumeDestination{echo}, -12.0);
    (void)renderer.render(4800);

    const std::vector<MixerModel::StripView> all = mixer.strips();
    REQUIRE(all.size() == project.tracks().size());
    for (std::size_t track = 0; track < all.size(); ++track) {
        CAPTURE(all[track].name);
        CHECK(all[track] == mixer.strip(track));
    }
    // So that there was something to compare.
    CHECK(all[0].volume_modulation.sources.size() == 2);
    CHECK(all[0].sends[0].modulation.automated);
    CHECK(all[1].pan_modulation.driven);
    CHECK(all[1].pan_modulation.modulated);
    CHECK(all[2].mute_modulation.lane); // which rests, as a clip from the Grid plays
    CHECK(all[2].pan_modulation.automated);
    CHECK(all[2].sends[1].modulation.driven);
    CHECK(all[3].volume_modulation.held);
    CHECK_FALSE(all[4].volume_modulation.lane);
}
