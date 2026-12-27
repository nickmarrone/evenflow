// SPDX-License-Identifier: AGPL-3.0-or-later

// What comes in from the audio device as the engine plays it: the hardware input of an
// Audio Track (TRK-31, TRK-32, IO-7), its monitor (TRK-34, TRK-36), and arming (TRK-37,
// TRK-38). What the Project keeps of it is in track_input_test.cpp, the notes in
// live_midi_input_test.cpp.

#include "level_mix.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using Catch::Approx;
using evenflow::test::set_hardware_inputs;
using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

constexpr std::uint32_t input_count = 4;

// A device of four inputs: a stereo one and two mono ones.
struct Rig {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer{engine,
                             {.sample_rate = 48000.0,
                              .max_block_frames = 64,
                              .input_channels = input_count,
                              .output_channels = 2}};

    Rig()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        set_hardware_inputs(engine, all());
    }
    static std::vector<HardwareInput> all()
    {
        return {{.name = "Field", .left = 0, .right = 1},
                {.name = "Mic", .left = 2, .right = {}},
                {.name = "Line", .left = 3, .right = {}}};
    }
    // An Audio Track without a clip that takes `input`, and hears it always. It is panned to
    // one side, where the gain is exactly 1 (MIX-2).
    TrackId taker(const std::string& input, InputMonitor monitor = InputMonitor::on,
                  double pan = -1.0)
    {
        const TrackId track = project.add_audio_track(input);
        project.set_hardware_input(track, input);
        project.set_input_monitor(track, monitor);
        project.set_track_pan(track, pan);
        engine.update(project);
        return track;
    }
    // Plays while each input stays at its level, and returns what Main plays.
    RenderedChannels hold(const std::vector<float>& levels, std::size_t frames = settled_after)
    {
        RenderedChannels inputs;
        for (const float level : levels) {
            inputs.emplace_back(frames, level);
        }
        return renderer.render(inputs);
    }
    float settled(const std::vector<float>& levels) { return hold(levels)[0].back(); }
};

// Something different on every input and every frame.
RenderedChannels noise(std::size_t frames)
{
    std::minstd_rand random(7);
    std::uniform_real_distribution<float> level(-0.9f, 0.9f);
    RenderedChannels channels(input_count, std::vector<float>(frames));
    for (auto& channel : channels) {
        for (float& sample : channel) {
            sample = level(random);
        }
    }
    return channels;
}

} // namespace

TEST_CASE("A hardware input comes out of Main bit for bit through an empty track",
          "[engine][TRK-31][IO-7]")
{
    Rig rig;
    const bool stereo = GENERATE(true, false);
    CAPTURE(stereo);
    for (const double pan : {-1.0, 1.0}) {
        (void)rig.taker(stereo ? "Field" : "Mic", InputMonitor::on, pan);
    }
    // The blocks end where they will: the last is a short one.
    const RenderedChannels in = noise(1000);
    const RenderedChannels out = rig.renderer.render(in);
    CHECK(out[0] == in[stereo ? 0 : 2]);
    CHECK(out[1] == in[stereo ? 1 : 2]);
}

TEST_CASE("A steady voltage stays one, and what is no number is silence", "[engine][IO-7]")
{
    Rig rig;
    (void)rig.taker("Mic");
    constexpr float third = 1.0f / 3.0f;
    for (const float level : {third, -1.5f}) {
        CHECK(rig.hold({0, 0, level, 0}, 48000)[0] == std::vector<float>(48000, level));
    }
    RenderedChannels in(input_count, std::vector<float>(8, third));
    in[2][3] = std::numeric_limits<float>::quiet_NaN();
    in[2][4] = std::numeric_limits<float>::infinity();
    CHECK(rig.renderer.render(in)[0]
          == std::vector<float>{third, third, third, 0, 0, third, third, third});
}

TEST_CASE("An input goes on in the middle of a block, where a Scene's time signature splits it",
          "[engine][IO-7][TR-13]")
{
    Rig rig;
    (void)rig.taker("Field");
    rig.project.set_launch_quantization({}); // at the next bar, on frame 96 000
    rig.project.set_scene_time_signature(0, TimeSignature{3, 8});
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.transport().play());
    (void)rig.renderer.render(95'001); // the bar is in the middle of a block then
    REQUIRE(rig.engine.launch_scene(rig.project.scenes()[0].id));
    const RenderedChannels in = noise(4000);
    const RenderedChannels out = rig.renderer.render(in);
    CHECK(rig.engine.transport().state().meter.signature == TimeSignature{3, 8});
    CHECK(out[0] == in[0]);
}

TEST_CASE("Several tracks may take the same input", "[engine][TRK-31][TRK-36]")
{
    Rig rig;
    const TrackId first = rig.taker("Mic");
    const TrackId second = rig.taker("Mic");
    CHECK(rig.settled({0, 0, 0.25f, 0}) == 0.5f);
    // It goes through the strip, and into what takes the track in.
    rig.project.set_track_mute(first, true);
    rig.engine.update(rig.project);
    CHECK(rig.settled({0, 0, 0.25f, 0}) == 0.25f);
    rig.project.set_track_mute(first, false);
    rig.project.set_track_output(first, AudioOutput::to_track(second));
    rig.project.set_track_volume(second, gain_to_db(0.5));
    rig.engine.update(rig.project);
    CHECK(rig.settled({0, 0, 0.25f, 0}) == Approx(0.25f));
    // What is only on the way from a soloed track brings no input of its own.
    rig.project.set_track_solo(first, true);
    rig.engine.update(rig.project);
    CHECK(rig.settled({0, 0, 0.25f, 0}) == Approx(0.125f));
}

TEST_CASE("An input the device lacks is silent until it is back", "[engine][TRK-32]")
{
    Rig rig;
    const TrackId track = rig.taker("Attic");
    CHECK(rig.settled({0.5f, 0.5f, 0.5f, 0.5f}) == 0.0f);
    set_hardware_inputs(rig.engine, {{.name = "Attic", .left = 1, .right = {}}});
    CHECK(rig.settled({0, 0.25f, 0.5f, 0.5f}) == 0.25f);
    CHECK(rig.project.track(track).audio_input.hardware == "Attic");
    // A channel the device does not have after all.
    set_hardware_inputs(rig.engine, {{.name = "Attic", .left = 40, .right = 41}});
    CHECK(rig.settled({0.5f, 0.5f, 0.5f, 0.5f}) == 0.0f);

    CHECK_THROWS_AS(set_hardware_inputs(rig.engine, {{.name = "", .left = 0, .right = {}}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(set_hardware_inputs(rig.engine, {{.name = "a", .left = 0, .right = {}},
                                                    {.name = "a", .left = 1, .right = {}}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(set_hardware_inputs(rig.engine, {{.name = "a", .left = 0, .right = 1},
                                                    {.name = "b", .left = 1, .right = {}}}),
                    std::invalid_argument);
    CHECK(rig.engine.connections().hardware_inputs.front().left == 40);
}

TEST_CASE("Another input, or none, comes without a click", "[engine][TRK-31][TRK-36]")
{
    Rig rig;
    const TrackId track = rig.taker("Mic");
    const std::vector<float> levels{0, 0, 0.5f, -0.5f};
    CHECK(rig.settled(levels) == 0.5f);
    const auto expect = [&](float before, float after) {
        rig.engine.update(rig.project);
        const std::vector<float> heard = rig.hold(levels)[0];
        CHECK(largest_step(heard, before) < 0.01f);
        CHECK(heard.back() == after);
    };
    rig.project.set_hardware_input(track, "Line");
    expect(0.5f, -0.5f);
    rig.project.set_track_input(track, std::nullopt);
    expect(-0.5f, 0.0f);
    rig.project.set_hardware_input(track, "Mic");
    rig.project.set_input_monitor(track, InputMonitor::on);
    expect(0.0f, 0.5f);
    // The same with the track itself.
    rig.project.remove_track(track);
    expect(0.5f, 0.0f);
}

TEST_CASE("A monitor on Auto lets a track's input be heard while it is armed and no clip sounds",
          "[engine][TRK-34][TRK-36][TRK-38]")
{
    Rig rig;
    const TrackId track = rig.taker("Mic", InputMonitor::automatic);
    const auto file =
        rig.sources.write("clip.wav", float_wav_file(48000, {std::vector<float>(192000, 0.125f)}));
    const ClipId clip = rig.project.import_audio_clip(track, 0, file).id;
    rig.engine.update(rig.project);
    float before = 0.0f;
    const auto expect = [&](float after, float step = 0.01f) {
        const std::vector<float> heard = rig.hold({0, 0, 0.5f, 0})[0];
        CHECK(largest_step(heard, before) < step);
        CHECK(heard.back() == Approx(after));
        before = heard.back();
    };
    const auto monitor = [&](InputMonitor wanted) {
        rig.project.set_input_monitor(track, wanted);
        rig.engine.update(rig.project);
    };
    expect(0.0f); // not armed
    rig.engine.recorder().arm(track, true);
    expect(0.5f);
    REQUIRE(rig.engine.launch_clip(track, clip));
    // Its clip sounds, and it is not recorded. The clip's first sample is a step of its own.
    expect(0.125f, 0.126f);
    monitor(InputMonitor::on);
    expect(0.625f);
    monitor(InputMonitor::off);
    expect(0.125f);
    REQUIRE(rig.engine.stop_track(track));
    expect(0.0f);
    monitor(InputMonitor::automatic); // the edit leaves it armed
    expect(0.5f);
    rig.engine.recorder().disarm_all();
    expect(0.0f);
    monitor(InputMonitor::on);
    expect(0.5f);
}

TEST_CASE("What can be recorded can be armed, several at once", "[engine][TRK-32][TRK-37][TRK-38]")
{
    Rig rig;
    const TrackId mic = rig.taker("Mic");
    const TrackId taker = rig.project.add_audio_track("Taker");
    rig.project.set_track_input(taker, mic);
    const TrackId empty = rig.project.add_audio_track("Empty");
    const TrackId missing = rig.project.add_audio_track("Missing");
    rig.project.set_hardware_input(missing, "Attic");
    const TrackId keys = rig.project.add_midi_track("Keys");
    const TrackId group = rig.project.add_group("Group");
    const TrackId echo = rig.project.add_return("Echo");
    const std::string document = project_document(rig.project);
    CHECK_FALSE(rig.engine.recorder().can_arm(keys)); // the engine has not been told of it
    rig.engine.update(rig.project);

    for (const TrackId track : {mic, taker, keys}) {
        CHECK(rig.engine.recorder().can_arm(track));
        rig.engine.recorder().arm(track, true);
    }
    CHECK(rig.engine.recorder().armed_tracks() == std::vector{mic, taker, keys});
    for (const TrackId track : {empty, missing, group, echo, main_track, TrackId{999}}) {
        CHECK_FALSE(rig.engine.recorder().can_arm(track));
        CHECK_THROWS_AS(rig.engine.recorder().arm(track, true), std::invalid_argument);
        rig.engine.recorder().arm(track, false);
    }
    rig.engine.recorder().arm(taker, false);
    CHECK(rig.engine.recorder().armed_tracks() == std::vector{mic, keys});
    CHECK_FALSE(rig.engine.recorder().is_armed(taker));
    CHECK(project_document(rig.project) == document);

    // One that was armed stays so while its input is missing, though it cannot be recorded.
    set_hardware_inputs(rig.engine, {});
    CHECK(rig.engine.recorder().is_armed(mic));
    CHECK_FALSE(rig.engine.recorder().can_arm(mic));
    set_hardware_inputs(rig.engine, Rig::all());
    CHECK(rig.engine.recorder().can_arm(mic));
    // Without an input, or gone, it is not armed any more.
    rig.project.set_track_input(mic, std::nullopt);
    rig.project.remove_track(keys);
    rig.engine.update(rig.project);
    CHECK(rig.engine.recorder().armed_tracks().empty());
}

TEST_CASE("What a track takes in is known while the audio thread goes over to an edit",
          "[engine][TRK-31][RT-2]")
{
    Rig rig;
    const TrackId track = rig.taker("Field");
    (void)rig.hold({0.1f, 0.1f, 0.0f, 0.0f});
    std::atomic<bool> ends{false};
    std::thread audio([&] {
        while (!ends.load()) {
            (void)rig.renderer.render(64);
        }
    });
    int unknown = 0;
    for (int n = 0; n < 300; ++n) {
        rig.project.set_track_volume(track, n % 2 == 0 ? -6.0 : 0.0);
        rig.engine.update(rig.project);
        for (int look = 0; look < 50; ++look) {
            unknown += rig.engine.recorder().taken_channels(track) == 2 ? 0 : 1;
        }
    }
    ends.store(true);
    audio.join();
    CHECK(unknown == 0);
}
