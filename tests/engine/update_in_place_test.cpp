// SPDX-License-Identifier: AGPL-3.0-or-later

// Which edits the graph takes while it plays and which need a new one (RT-2): the Engine says so
// itself, from the document before and after.

#include "wav_writer.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

// A steady sound through an effect and a Stack with a Layer and a Macro, sent to a Return.
struct Song {
    evenflow::test::TempFolder sources;
    evenflow::test::TempFolder folder;
    Project project{folder.path(), 2};
    TrackId track = project.add_audio_track("Audio");
    TrackId other = project.add_midi_track("Keys");
    TrackId echo = project.add_return("Echo");
    DeviceId utility = project.add_device(track, EffectDevice::of(EffectKind::utility));
    DeviceId stack = project.add_device(track, StackDevice::of(StackRole::effect));
    LayerId layer = project.add_layer(track, stack);
    DeviceId on_main = project.add_device(project.main().id, EffectDevice::of(EffectKind::utility));
    ClipId clip{};

    Song()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const std::vector<std::vector<float>> sound(2, std::vector<float>(96000, 0.1f));
        clip = project
                   .import_audio_clip(
                       track, 0,
                       sources.write("sound.wav", evenflow::test::float_wav_file(48000, sound)))
                   .id;
        project.set_send_level(track, echo, -12.0);
        project.set_crossfade_side(track, CrossfadeSide::a);
    }
    void change_effect(const std::function<void(EffectDevice&)>& change)
    {
        project.change_device<EffectDevice>(track, utility, change);
    }
};

struct Player {
    Engine engine;
    OfflineRenderer renderer{engine, stereo};

    void play(const Song& song)
    {
        engine.update(song.project, song.project.snapshot());
        REQUIRE(engine.launch_clip(song.track, song.clip));
    }
    std::pair<double, double> level()
    {
        const RenderedChannels heard = renderer.render(9600); // every ramp has ended
        return {heard[0].back(), heard[1].back()};
    }
};

struct Edit {
    std::string name;
    std::function<void(Song&)> make;
};

const std::vector<Edit>& taken_in_place()
{
    static const std::vector<Edit> all{
        {"volume", [](Song& song) { song.project.set_track_volume(song.track, -6.0); }},
        {"pan", [](Song& song) { song.project.set_track_pan(song.track, 0.5); }},
        {"mute", [](Song& song) { song.project.set_track_mute(song.track, true); }},
        {"solo", [](Song& song) { song.project.set_track_solo(song.other, true); }},
        {"solo safe", [](Song& song) { song.project.set_solo_safe(song.echo, true); }},
        {"Send", [](Song& song) { song.project.set_send_level(song.track, song.echo, 0.0); }},
        {"Send from -inf",
         [](Song& song) { song.project.set_send_level(song.other, song.echo, 0.0); }},
        {"Send pre-fader",
         [](Song& song) {
             song.project.set_track_volume(song.track, -6.0);
             song.project.set_send_pre_fader(song.track, song.echo, true);
         }},
        {"Main's volume", [](Song& song) { song.project.set_main_volume(-6.0); }},
        {"crossfader", [](Song& song) { song.project.set_crossfader(0.5); }},
        {"crossfader curve",
         [](Song& song) { song.project.set_crossfade_curve(CrossfadeCurve::straight); }},
        {"crossfader side",
         [](Song& song) {
             song.project.set_crossfade_side(song.echo, CrossfadeSide::b);
             song.project.set_crossfader(-1.0);
         }},
        {"amount of groove", [](Song& song) { song.project.set_groove_amount(0.5); }},
        {"effect",
         [](Song& song) {
             song.project.set_effect_setting(song.track, song.utility, UtilitySetting::gain, -6.0);
         }},
        {"effect on Main",
         [](Song& song) {
             song.project.set_effect_setting(song.project.main().id, song.on_main,
                                             UtilitySetting::gain, -6.0);
         }},
        {"other state of an effect",
         [](Song& song) {
             song.change_effect([](EffectDevice& effect) {
                 effect.switch_state();
                 effect.values[UtilitySetting::gain] = -3.0;
             });
         }},
        {"Layer's strip",
         [](Song& song) { song.project.set_layer_strip(song.layer, {.volume_db = -6.0}); }},
        {"Layer Selector",
         [](Song& song) {
             song.project.set_device(song.track, song.stack, &StackDevice::selector, 5);
         }},
        {"Macro",
         [](Song& song) {
             Macro macro = song.project.track(song.track).device<StackDevice>(song.stack)->macros[0];
             macro.value = 0.75;
             song.project.set_macro(macro);
         }},
        {"tempo", [](Song& song) { song.project.set_tempo(Tempo::from_bpm(90.0)); }},
    };
    return all;
}

const std::vector<Edit>& needing_a_graph()
{
    static const std::vector<Edit> all{
        {"clip gain", [](Song& song) { song.project.set_clip_gain_db(song.clip, -6.0); }},
        {"volume and clip gain",
         [](Song& song) {
             song.project.set_track_volume(song.track, -6.0);
             song.project.set_clip_gain_db(song.clip, -6.0);
         }},
        {"effect switched off",
         [](Song& song) {
             song.change_effect([](EffectDevice& effect) { effect.enabled = false; });
         }},
        {"effect added",
         [](Song& song) {
             (void)song.project.add_device(song.track, EffectDevice::of(EffectKind::utility));
         }},
        {"effects in another order",
         [](Song& song) { song.project.move_device(song.track, song.utility, 1); }},
        {"effect on Main switched off",
         [](Song& song) {
             song.project.change_device<EffectDevice>(
                 song.project.main().id, song.on_main,
                 [](EffectDevice& effect) { effect.enabled = false; });
         }},
        {"track added", [](Song& song) { (void)song.project.add_midi_track("More"); }},
        {"track moved", [](Song& song) { song.project.move_track(song.other, 0); }},
        {"track delay",
         [](Song& song) {
             song.project.set_track_delay(song.track, {.amount = 5.0});
         }},
        {"automation",
         [](Song& song) {
             song.project.set_automation(TrackVolumeDestination{song.track},
                                         {{.tick = 0, .value = -6.0}});
         }},
        {"Amount",
         [](Song& song) {
             (void)song.project.add_offset(LaunchSource{song.track},
                                           TrackPanDestination{song.track}, 0.5);
         }},
        {"clip on the Timeline",
         [](Song& song) {
             (void)song.project.place_clip(song.track, song.project.as_on_timeline(song.clip), 0);
         }},
        {"time signature",
         [](Song& song) { song.project.set_time_signature(TimeSignature{3, 4}); }},
        {"tuning",
         [](Song& song) {
             song.project.set_tuning(ChosenTuning(TuningSettings{.reference_hz = 430.0}));
         }},
    };
    return all;
}

} // namespace

TEST_CASE("The graph takes a control that moves, and plays as a new one would",
          "[engine][RT-2][MIX-1]")
{
    const Edit& edit = taken_in_place().at(GENERATE(range(std::size_t{0}, std::size_t{20})));
    REQUIRE(taken_in_place().size() == 20);
    INFO(edit.name);
    Song song;
    Player player;
    player.play(song);
    (void)player.level();
    const ProjectSnapshot before = song.project.snapshot();

    edit.make(song);
    const ProjectSnapshot after = song.project.snapshot(&before);
    REQUIRE_FALSE(after == before);
    CHECK(player.engine.update_in_place(song.project, after));
    Player anew;
    anew.play(song);
    (void)anew.level();
    const auto [left, right] = player.level();
    const auto [new_left, new_right] = anew.level();
    CHECK(left == Approx(new_left).margin(1e-6));
    CHECK(right == Approx(new_right).margin(1e-6));
    CHECK(player.engine.transport().state().tempo == song.project.tempo());

    // And back, as an undo puts it.
    song.project.restore(before);
    CHECK(player.engine.update_in_place(song.project, before));
}

TEST_CASE("Any other edit needs a new graph, and the one that plays is left alone",
          "[engine][RT-2]")
{
    const Edit& edit = needing_a_graph().at(GENERATE(range(std::size_t{0}, std::size_t{14})));
    REQUIRE(needing_a_graph().size() == 14);
    INFO(edit.name);
    Song song;
    Player player;
    player.play(song);
    const auto was = player.level();
    const ProjectSnapshot before = song.project.snapshot();

    edit.make(song);
    const ProjectSnapshot after = song.project.snapshot(&before);
    CHECK_FALSE(player.engine.update_in_place(song.project, after));
    CHECK(player.level() == was);

    // Until the engine has it, so does all that comes after it.
    song.project.set_track_pan(song.other, 0.5);
    const ProjectSnapshot later = song.project.snapshot(&after);
    CHECK_FALSE(player.engine.update_in_place(song.project, later));
    player.engine.update(song.project, later);
    song.project.set_track_pan(song.other, -0.5);
    CHECK(player.engine.update_in_place(song.project, song.project.snapshot(&later)));
}

TEST_CASE("An engine that was not told of the document takes nothing in place", "[engine][RT-2]")
{
    Song song;
    Engine engine;
    CHECK_FALSE(engine.update_in_place(song.project, song.project.snapshot()));
    engine.update(song.project, song.project.snapshot());
    CHECK(engine.update_in_place(song.project, song.project.snapshot()));
    engine.update(song.project);
    CHECK_FALSE(engine.update_in_place(song.project, song.project.snapshot()));
}
