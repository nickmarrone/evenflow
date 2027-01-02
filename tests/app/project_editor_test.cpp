// SPDX-License-Identifier: AGPL-3.0-or-later

// An edit happens whole or not at all: the document, the engine and the undo
// history take it together (PRJ-30), and a drag reaches the engine now and then.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Approx;
using evenflow::app::Delivery;
using evenflow::app::Gesture;
using evenflow::app::ProjectEditor;
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::project_document;
using evenflow::engine::Tempo;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

// A track playing a constant, so that the output says which gain the engine has.
struct Rig {
    TempFolder sources;
    TempFolder folder;
    std::chrono::steady_clock::time_point now{};
    bool clock_fails = false;
    Project project{folder.path(), 2};
    Engine engine;
    OfflineRenderer renderer{engine, stereo};
    evenflow::engine::TrackId track = play_level();
    ProjectEditor editor{project, engine, [this] {
                             if (clock_fails) {
                                 throw std::runtime_error("no clock");
                             }
                             return now;
                         }};

    // The document the editor starts from.
    evenflow::engine::TrackId play_level()
    {
        project.set_launch_quantization(evenflow::engine::LaunchQuantization::none());
        const auto id = project.add_audio_track("Audio 1");
        const std::vector<float> samples(480000, 0.25f);
        const auto file = sources.write("level.wav", float_wav_file(48000, {samples}));
        const auto clip = project.import_audio_clip(id, 0, file).id;
        engine.update(project);
        REQUIRE(engine.launch_clip(id, clip));
        return id;
    }

    // The gain, in dB, the engine plays the clip at.
    double heard_db()
    {
        (void)renderer.render(4800);
        const double unity = 0.25 * evenflow::engine::pan_gains(0.0).left;
        return 20.0 * std::log10(static_cast<double>(renderer.render(64)[0].back()) / unity);
    }

    Tempo heard_tempo()
    {
        (void)renderer.render(64);
        return engine.transport().state().tempo;
    }

    void set_gain(double db, Gesture gesture = {}, Delivery delivery = {})
    {
        editor.edit(
            "Change Clip Gain", [&] { project.set_clip_gain_db(project.clip_at(track, 0),
                db); }, gesture, delivery);
    }
};

} // namespace

TEST_CASE("An edit reaches the engine and is an undo step", "[app][PRJ-30][RT-2]")
{
    Rig rig;
    const std::string before = project_document(rig.project);
    rig.set_gain(-6.0);
    CHECK(rig.heard_db() == Approx(-6.0).margin(0.01));
    REQUIRE(rig.editor.history().size() == 1);
    CHECK(rig.editor.history().undo_name() == "Change Clip Gain");

    REQUIRE(rig.editor.undo());
    CHECK(project_document(rig.project) == before);
    CHECK(rig.heard_db() == Approx(0.0).margin(0.01));
    REQUIRE(rig.editor.redo());
    CHECK(rig.heard_db() == Approx(-6.0).margin(0.01));
    REQUIRE(rig.editor.go_to(0));
    CHECK(rig.heard_db() == Approx(0.0).margin(0.01));
    CHECK_FALSE(rig.editor.undo());
    CHECK_FALSE(rig.editor.go_to(7));
}

TEST_CASE("An edit that refuses or changes nothing is no step", "[app][PRJ-30]")
{
    Rig rig;
    const std::string message
        = rig.editor.edit("Change Clip Gain", [] { return std::string("Not today."); });
    CHECK(message == "Not today.");
    CHECK(rig.editor.edit("Change Clip Gain", [] { return std::string(); }).empty());
    rig.set_gain(0.0); // as it is
    CHECK(rig.editor.history().size() == 0);
    CHECK_FALSE(rig.editor.history().can_undo());
}

TEST_CASE("An edit that fails half way leaves the Project as it was", "[app][PRJ-30][RT-2]")
{
    Rig rig;
    rig.set_gain(-6.0);
    const std::string before = project_document(rig.project);
    CHECK_THROWS_AS(rig.editor.edit("Two Things",
                                    [&] {
                                        rig.project.set_clip_gain_db(
                                            rig.project.clip_at(rig.track, 0),
                                            -20.0);
                                        throw std::runtime_error("the second thing");
                                    }),
                    std::runtime_error);
    CHECK(project_document(rig.project) == before);
    CHECK(rig.editor.history().size() == 1);
    rig.editor.poll();
    CHECK(rig.heard_db() == Approx(-6.0).margin(0.01));

    // The next edit is a step of its own, without what failed.
    rig.editor.edit("Rename Track", [&] { rig.project.rename_track(rig.track, "Drums"); });
    CHECK(rig.editor.history().size() == 2);
    REQUIRE(rig.editor.undo());
    CHECK(project_document(rig.project) == before);
}

TEST_CASE("An edit the engine cannot be given is taken back", "[app][PRJ-30][RT-2]")
{
    Rig rig;
    const std::string before = project_document(rig.project);
    rig.clock_fails = true;
    CHECK_THROWS_AS(rig.set_gain(-6.0), std::runtime_error);
    CHECK(project_document(rig.project) == before);
    CHECK(rig.editor.history().size() == 0);
    rig.clock_fails = false;
    rig.editor.poll();
    CHECK(rig.heard_db() == Approx(0.0).margin(0.01));
}

TEST_CASE("A drag is one step and reaches the engine now and then", "[app][PRJ-30][AUD-42][RT-2]")
{
    Rig rig;
    const Gesture drag = Gesture::start();
    const Delivery every = Delivery::every(50ms);
    rig.set_gain(-1.0, drag, every);
    CHECK(rig.heard_db() == Approx(-1.0).margin(0.01));
    rig.now += 20ms;
    rig.set_gain(-2.0, drag, every);
    rig.editor.poll();
    CHECK(rig.heard_db() == Approx(-1.0).margin(0.01));
    rig.now += 30ms;
    rig.editor.poll();
    CHECK(rig.heard_db() == Approx(-2.0).margin(0.01));
    CHECK(rig.editor.history().size() == 1);

    SECTION("another edit takes with it what the drag held back")
    {
        rig.set_gain(-3.0, drag, every);
        rig.editor.edit("Rename Track", [&] { rig.project.rename_track(rig.track, "Drums"); });
        CHECK(rig.heard_db() == Approx(-3.0).margin(0.01));
        CHECK(rig.editor.history().size() == 2);
    }
    SECTION("an undo leaves nothing held back")
    {
        rig.set_gain(-3.0, drag, every);
        REQUIRE(rig.editor.undo());
        CHECK(rig.heard_db() == Approx(0.0).margin(0.01));
        rig.now += 1s;
        rig.editor.poll();
        CHECK(rig.heard_db() == Approx(0.0).margin(0.01));
    }
    SECTION("what costs more waits until the drag is still")
    {
        const Gesture slow = Gesture::start();
        for (const double db : {-3.0, -4.0, -5.0}) {
            rig.now += 200ms;
            rig.set_gain(db, slow, Delivery::once_still(250ms));
            rig.editor.poll();
            CHECK(rig.heard_db() == Approx(-2.0).margin(0.01));
        }
        rig.now += 250ms;
        rig.editor.poll();
        CHECK(rig.heard_db() == Approx(-5.0).margin(0.01));
    }
}

TEST_CASE("A mixer move and a tempo change reach the engine without a new graph",
          "[app][MIX-1][TR-5]")
{
    Rig rig;
    rig.editor.edit(
        "Change Volume", [&] { rig.project.set_track_volume(rig.track, -9.0); });
    CHECK(rig.heard_db() == Approx(-9.0).margin(0.01));
    rig.editor.edit(
        "Change Tempo", [&] { rig.project.set_tempo(Tempo::from_bpm(90.0)); });
    CHECK(rig.heard_tempo() == Tempo::from_bpm(90.0));
    CHECK(rig.editor.history().size() == 2);

    REQUIRE(rig.editor.undo());
    CHECK(rig.heard_tempo() == rig.project.tempo());
    CHECK_FALSE(rig.project.tempo() == Tempo::from_bpm(90.0));
    REQUIRE(rig.editor.undo());
    CHECK(rig.heard_db() == Approx(0.0).margin(0.01));
}

TEST_CASE("A control moved in the middle of a drag takes along what waits", "[app][PRJ-30][RT-2]")
{
    Rig rig;
    const auto every = Delivery::every(250ms);
    rig.set_gain(-1.0, Gesture::start(), every);
    rig.set_gain(-2.0, Gesture::start(), every); // waits
    CHECK(rig.heard_db() == Approx(-1.0).margin(0.01));
    rig.editor.edit("Change Volume", [&] { rig.project.set_track_volume(rig.track, -9.0); });
    CHECK(rig.heard_db() == Approx(-11.0).margin(0.01));
    // And then no longer needs a graph, however often it may have one.
    rig.editor.edit(
        "Change Volume", [&] { rig.project.set_track_volume(rig.track, -3.0); }, {}, every);
    CHECK(rig.heard_db() == Approx(-5.0).margin(0.01));
}
