// SPDX-License-Identifier: AGPL-3.0-or-later

// Still sounding (UI-105): what is listed as it sounds without a clip, and what goes on for
// ever. Its place in the window is in tests/ui/perform_test.cpp.

#include <evenflow/app/perform_model.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include "../engine/wav_writer.hpp"
#include "plugin_test_support.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

// An Audio Track with half a second of sound, which sends to a Return and is in a Group.
struct Rig {
    static constexpr double poll = 0.05;

    TempFolder sources;
    TempFolder scratch;
    engine::Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    ModulationModel modulation{session, engine};
    MixerModel mixer{session.editor(), engine};
    PerformModel perform{session, engine, mixer, chain, modulation};
    engine::OfflineRenderer renderer{
        engine, {.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2}};
    engine::TrackId track = project().tracks().front().id;
    engine::TrackId to{};
    engine::TrackId group{};
    engine::ClipId clip{};

    Rig()
    {
        session.editor().edit("Set Up", [&] {
            project().set_launch_quantization(engine::LaunchQuantization::none());
            const auto file =
                sources.write("tone.wav", float_wav_file(48000, {std::vector<float>(48000 * 10, 0.25F)}));
            clip = project().import_audio_clip(track, 0, file).id;
            to = project().add_return("Hall");
            project().set_send_level(track, to, 0.0);
            group = project().group_tracks({track}, "Group");
        });
    }
    engine::Project& project() { return session.project(); }
    engine::DeviceId add(engine::TrackId on, engine::EffectKind kind)
    {
        engine::DeviceId device{};
        session.editor().edit("Add Effect", [&] {
            device = project().add_device(on, engine::EffectDevice::of(kind));
        });
        return device;
    }
    void set(engine::TrackId on, engine::DeviceId device, std::size_t setting, double value)
    {
        session.editor().edit("Set Effect", [&] {
            project().set_effect_setting(on, device, setting, value);
        });
    }
    // Plays on, and looks at the list at the rate the window does.
    std::vector<PerformModel::Still> play(double seconds)
    {
        std::vector<PerformModel::Still> list;
        for (double at = 0.0; at < seconds; at += poll) {
            (void)renderer.render(static_cast<std::size_t>(48000 * poll));
            mixer.poll_meters(poll);
            list = perform.still_sounding(poll);
        }
        return list;
    }
    void start() { REQUIRE(engine.launch_clip(track, clip)); }
    void stop() { REQUIRE(engine.stop_track(track)); }
};

} // namespace

TEST_CASE("A frozen reverb and a delay at 110 % are listed, each cleared by itself",
          "[app][UI-105]")
{
    Rig rig;
    using engine::EffectKind;
    const engine::DeviceId delay = rig.add(rig.track, EffectKind::delay);
    const engine::DeviceId reverb = rig.add(rig.to, EffectKind::reverb);
    CHECK(rig.play(1.0).empty());
    rig.set(rig.track, delay, engine::DelaySetting::feedback, 110.0);
    rig.start();
    // While the clip plays, too; and nothing else is, though all of it sounds.
    auto list = rig.play(1.0);
    REQUIRE(list.size() == 1);
    CHECK(list[0].device == delay);
    CHECK(list[0].what == "Delay, 110% feedback");
    CHECK(list[0].grows);

    rig.set(rig.to, reverb, engine::ReverbSetting::freeze, 1.0);
    list = rig.play(0.2);
    REQUIRE(list.size() == 2);
    CHECK(list[1].name == "Hall");
    CHECK(list[1].what == "Reverb, frozen");
    CHECK_FALSE(list[1].grows);

    // Clear lets go of the frozen one, as one step.
    rig.stop();
    rig.play(1.0);
    CHECK(rig.mixer.sounds(rig.to));
    CHECK(rig.perform.clear(list[1]).empty());
    CHECK(rig.modulation
              .control(engine::EffectSettingDestination{reverb, engine::ReverbSetting::freeze})
              ->value
          == 0.0);
    REQUIRE(rig.session.editor().undo());
    CHECK(rig.modulation
              .control(engine::EffectSettingDestination{reverb, engine::ReverbSetting::freeze})
              ->value
          == 1.0);
    REQUIRE(rig.session.editor().redo());

    // And the delay is emptied, but stays there: the next clip would go round again.
    CHECK(rig.perform.clear(list[0]).empty());
    rig.play(3.0);
    CHECK_FALSE(rig.mixer.sounds(rig.track));
    CHECK(rig.play(1.0).size() == 1);
    // One that is switched off passes on what comes, and is not listed.
    REQUIRE(rig.perform.set_device_on(delay, false).empty());
    CHECK(rig.play(1.0).empty());
}

TEST_CASE("Only the track that rings out is listed, not what it goes through",
          "[app][UI-105]")
{
    Rig rig;
    const engine::DeviceId delay = rig.add(rig.track, engine::EffectKind::delay);
    rig.set(rig.track, delay, engine::DelaySetting::feedback, 95.0);
    rig.start();
    CHECK(rig.play(2.0).empty());
    rig.stop();
    CHECK(rig.play(0.2).empty()); // the end of the clip is not taken for one
    const auto list = rig.play(1.0);
    REQUIRE(list.size() == 1);
    CHECK(list[0].track == rig.track);
    CHECK(list[0].what == "rings out");
    CHECK(list[0].device == engine::DeviceId{});
    CHECK(rig.perform.clear(list[0]).empty());
    CHECK(rig.play(1.0).empty());
}

TEST_CASE("A Return, a Group and Main are listed for what rings in them alone",
          "[app][UI-105]")
{
    enum class On { to, group, main };
    for (const On on : {On::to, On::group, On::main}) {
        Rig rig;
        const engine::TrackId bus = on == On::to      ? rig.to
                                    : on == On::group ? rig.group
                                                      : engine::main_track;
        CAPTURE(static_cast<int>(on));
        const engine::DeviceId delay = rig.add(bus, engine::EffectKind::delay);
        rig.set(bus, delay, engine::DelaySetting::feedback, 95.0);
        rig.start();
        CHECK(rig.play(1.0).empty());
        rig.stop();
        const auto list = rig.play(1.0);
        REQUIRE(list.size() == 1);
        CHECK(list[0].track == bus);
        CHECK(list[0].what == "rings out");
        CHECK(rig.perform.clear(list[0]).empty());
        CHECK(rig.play(1.0).empty());
    }
}

TEST_CASE("A track that ends with its clip is never listed", "[app][UI-105]")
{
    Rig rig;
    rig.start();
    CHECK(rig.play(1.0).empty());
    rig.stop();
    for (int n = 0; n < 30; ++n) {
        CHECK(rig.play(0.05).empty());
    }
}
