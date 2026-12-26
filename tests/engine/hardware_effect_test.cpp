// SPDX-License-Identifier: AGPL-3.0-or-later

// Gear outside the computer in place of an audio effect (HWD-4 to HWD-7, HWD-10 to HWD-12): the
// sound goes out, comes back in, and is in time with the mix.

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

using evenflow::test::set_hardware_inputs;
using evenflow::test::set_outboards;
using evenflow::test::set_outputs;

namespace {

constexpr std::uint32_t trip = 700; // of the loopback
constexpr std::size_t length = 24'000;

EffectDevice hardware()
{
    EffectDevice made = EffectDevice::of(EffectKind::hardware_effect);
    made.cables.output = "To gear";
    made.cables.input = "From gear";
    return made;
}

// Hands the blocks on, and keeps what goes to the outputs. The gear on channels 4 and 5 is a
// cable, or turns the sound upside down.
struct Kept final : AudioCallback {
    explicit Kept(Engine& to) : engine(to) {}
    void prepare(const AudioFormat& format) override { engine.prepare(format); }
    void process(const AudioBlock& block) noexcept override
    {
        engine.process(block);
        for (std::size_t n = 0; n < out.size(); ++n) {
            out[n].insert(out[n].end(), block.outputs[n], block.outputs[n] + block.frames);
        }
        for (const std::size_t side : {0U, 1U}) {
            for (std::uint32_t n = 0; late > 0 && n < block.frames; ++n) {
                std::vector<float>& line = lines.at(side);
                line.resize(late);
                std::swap(block.outputs[4 + side][n], line[at.at(side)]);
                at.at(side) = (at.at(side) + 1) % late;
            }
        }
        for (const std::size_t channel : {4U, 5U}) {
            for (std::uint32_t n = 0; turns && n < block.frames; ++n) {
                block.outputs[channel][n] *= -1.0F;
            }
        }
    }
    void release() noexcept override { engine.release(); }
    Engine& engine;
    bool turns = false;
    std::size_t late = 0; // so many frames the gear takes itself
    std::array<std::vector<float>, 2> lines;
    std::array<std::size_t, 2> at{};
    std::array<std::vector<float>, 6> out;
};

// Noise on a track, and the same on another one that is not heard until it is asked for.
struct Rig {
    Rig()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        std::mt19937 random(1); // NOLINT: the same each time
        std::uniform_real_distribution<float> noise(-0.25F, 0.25F);
        std::vector<float> sound(4 * length);
        std::ranges::generate(sound, [&] { return noise(random); });
        const auto file = folder.write("noise.wav", float_wav_file(48'000, {sound}));
        clip = project.import_audio_clip(track, 0, file).id;
        other_clip = project.import_audio_clip(other, 0, file).id;
        join(true);
        device.start();
    }
    ~Rig() { device.stop(); }
    void join(bool there)
    {
        set_outputs(engine, {}, {}, {{.name = there ? "To gear" : "Another", .left = 4, .right = 5}});
        set_hardware_inputs(engine,
            {{.name = "From gear", .left = 4, .right = 5, .trip_frames = trip}});
    }
    void update()
    {
        engine.update(project);
        device.step(6400);
    }
    // What is heard of one of the tracks from where both are launched.
    std::array<std::vector<float>, 6> play(bool of_other = false)
    {
        project.set_track_mute(track, of_other);
        project.set_track_mute(other, !of_other);
        update();
        kept.out = {};
        REQUIRE(engine.launch_clip(track, clip));
        REQUIRE(engine.launch_clip(other, other_clip));
        device.step(length);
        REQUIRE(engine.stop_all());
        device.step(4800);
        for (std::vector<float>& each : kept.out) {
            each.resize(length);
        }
        return kept.out;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId track = project.add_audio_track("Through the gear");
    TrackId other = project.add_audio_track("Other");
    ClipId clip{};
    ClipId other_clip{};
    Engine engine;
    Kept kept{engine};
    LoopbackDevice device{kept,
                          {.sample_rate = 48'000.0,
                           .max_block_frames = 64,
                           .input_channels = 6,
                           .output_channels = 6},
                          trip};
};

float farthest(const std::vector<float>& one, const std::vector<float>& other, std::size_t from = 0)
{
    REQUIRE(one.size() == other.size());
    float most = 0.0F;
    for (std::size_t n = from; n < one.size(); ++n) {
        most = std::max(most, std::fabs(one[n] - other[n]));
    }
    return most;
}

float loudest(const std::vector<float>& sound)
{
    float most = 0.0F;
    for (const float each : sound) {
        most = std::max(most, std::fabs(each));
    }
    return most;
}

} // namespace

TEST_CASE("Sound through the gear is in time with a track that is not, on the sample",
          "[engine][HWD-4][HWD-7]")
{
    Rig rig;
    const bool on_main = GENERATE(false, true);
    CAPTURE(on_main);
    const TrackId at = on_main ? main_track : rig.track;
    const DeviceId id = rig.project.add_device(at, hardware());
    rig.update();
    CHECK(rig.engine.compensated_latency() == trip);
    const auto through = rig.play();
    REQUIRE(loudest(through[0]) > 0.1F);
    if (!on_main) {
        CHECK(loudest(through[4]) > 0.1F);
        CHECK(farthest(through[0], rig.play(true)[0]) < 1e-6F);
    }

    // The dry side is as late as the wet one: with a cable, Mix changes nothing.
    rig.project.change_device<EffectDevice>(at, id, [](EffectDevice& device) {
        device.values[HardwareEffectSetting::mix] = 50.0;
    });
    CHECK(farthest(through[0], rig.play()[0]) < 1e-6F);
    // And gear that turns it upside down takes it away.
    rig.kept.turns = true;
    CHECK(loudest(rig.play()[0]) < 1e-6F);
}

TEST_CASE("Send and Return are gains of what goes out and comes back", "[engine][HWD-4][HWD-12]")
{
    Rig rig;
    const DeviceId id = rig.project.add_device(rig.track, hardware());
    const auto plain = rig.play();
    rig.project.change_device<EffectDevice>(rig.track, id, [](EffectDevice& device) {
        device.values[HardwareEffectSetting::send] = -6.0;
        device.values[HardwareEffectSetting::back] = 12.0;
    });
    const auto changed = rig.play();
    CHECK(std::fabs(loudest(changed[4]) / loudest(plain[4]) - 0.5012F) < 0.001F);
    CHECK(std::fabs(loudest(changed[0]) / loudest(plain[0]) - 1.9953F) < 0.004F);
    for (const std::size_t setting : {HardwareEffectSetting::send, HardwareEffectSetting::back,
                                      HardwareEffectSetting::mix}) {
        CHECK(rig.project.has(EffectSettingDestination{id, setting}));
    }
    CHECK_FALSE(rig.project.has(EffectSettingDestination{id, HardwareEffectSetting::time}));
}

TEST_CASE("Off, or with its output missing, it passes its sound on as late as before",
          "[engine][HWD-6][HWD-11][TRK-3]")
{
    Rig rig;
    const DeviceId id = rig.project.add_device(rig.track, hardware());
    rig.kept.turns = true; // so that it is known which is heard
    const auto through = rig.play();
    const auto other = rig.play(true);
    REQUIRE(farthest(through[0], other[0]) > 0.1F);
    const bool off = GENERATE(true, false);
    CAPTURE(off);
    if (off) {
        rig.project.change_device<EffectDevice>(
            rig.track, id, [](EffectDevice& device) { device.enabled = false; });
    } else {
        rig.join(false);
    }
    const auto passed = rig.play();
    CHECK(rig.engine.compensated_latency() == trip);
    CHECK(farthest(passed[0], other[0]) < 1e-6F);
    CHECK(loudest(passed[4]) == 0.0F);
    // And it is used again.
    if (off) {
        rig.project.change_device<EffectDevice>(
            rig.track, id, [](EffectDevice& device) { device.enabled = true; });
    } else {
        rig.join(true);
    }
    CHECK(farthest(rig.play()[0], through[0]) < 1e-6F);
}

TEST_CASE("With nowhere to send, or nothing that comes back, it is not there", "[engine][HWD-4]")
{
    Rig rig;
    EffectDevice device = hardware();
    (GENERATE(true, false) ? device.cables.output : device.cables.input).reset();
    (void)rig.project.add_device(rig.track, device);
    const auto passed = rig.play();
    CHECK(rig.engine.compensated_latency() == 0);
    CHECK(loudest(passed[4]) == 0.0F);
    CHECK(farthest(passed[0], rig.play(true)[0]) < 1e-6F);
}

TEST_CASE("A Hardware Effect in a Layer, and one in an Outboard", "[engine][HWD-4][HWD-10]")
{
    Rig rig;
    EffectDevice device = hardware();
    SECTION("in a Layer, beside one that is dry")
    {
        StackDevice stack = StackDevice::of(StackRole::effect);
        stack.layers.resize(2);
        stack.layers[0].devices.emplace_back(device);
        (void)rig.project.add_device(rig.track, stack);
        rig.kept.turns = true;
        CHECK(loudest(rig.play()[0]) < 1e-6F); // the one takes the other away
    }
    SECTION("an Outboard's time counts")
    {
        device.values[HardwareEffectSetting::time] = 50.0;
        set_outboards(rig.engine, {{.name = "Rack", .outputs = {4, 5}, .trip_frames = trip}});
        (void)rig.project.add_device(rig.track, device);
        const auto through = rig.play();
        CHECK(rig.engine.compensated_latency() == trip);
        CHECK(farthest(through[0], rig.play(true)[0]) < 1e-6F);
    }
}

TEST_CASE("What an effect takes is measured with a click", "[engine][HWD-8]")
{
    Rig rig;
    rig.update();
    CHECK_FALSE(rig.engine.begin_click_test("Nowhere", "From gear"));
    REQUIRE(rig.engine.begin_click_test("To gear", "From gear"));
    rig.device.step(48'000 * 13 / 10);
    REQUIRE(rig.engine.answer_test().state() == AnswerTest::State::done);
    CHECK(rig.engine.answer_test().frames() == trip);
}

TEST_CASE("A Hardware Effect is kept in the Project with its cables", "[engine][HWD-4][HWD-11]")
{
    const TempFolder folder;
    Project project{folder.path(), 1};
    EffectDevice device = hardware();
    device.values = {-6.0, 3.0, 40.0, 1.5};
    (void)project.add_device(main_track, device);
    CHECK_FALSE(takes_instrument_position(Device(device)));
    CHECK(is_audio_effect(Device(device)));
    save_project(project);
    CHECK(open_project(folder.path()).main() == project.main());
}

TEST_CASE("Gear on a Return, with a time of its own, lines up with what it is sent",
          "[engine][HWD-7][HWD-11][scenario-55]")
{
    Rig rig;
    rig.kept.late = 96;
    const TrackId room = rig.project.add_return("Room");
    EffectDevice gear = hardware();
    gear.values[HardwareEffectSetting::time] = 2.0; // ms, which are these 96 frames
    (void)rig.project.add_device(room, gear);
    rig.project.set_send_level(rig.track, room, 0.0);
    // The other track is as late, and is not sent there.
    const std::vector<float> alone = rig.play(true)[0];
    CHECK(rig.engine.compensated_latency() == trip + 96);
    // The sound and the same through the gear, one on the other. The Return's Pan stands on the
    // side where it changes nothing (MIX-2).
    rig.project.set_track_pan(room, -1.0);
    const auto twice = [&](const std::vector<float>& sound, std::size_t from) {
        for (std::size_t n = from; n + 4'800 < length; n += 7) {
            if (std::fabs(sound[n] - 2.0F * alone[n]) > 1e-4F) {
                return false;
            }
        }
        return true;
    };
    REQUIRE(std::ranges::any_of(alone, [](float each) { return std::fabs(each) > 0.05F; }));
    CHECK(twice(rig.play()[0], 4'800));

    // Without its input it lets the sound by, as late as before, and then it is back.
    set_hardware_inputs(rig.engine, {{.name = "Mic", .left = 0, .right = {}, .trip_frames = trip}});
    CHECK(twice(rig.play()[0], 4'800));
    rig.join(true);
    CHECK(twice(rig.play()[0], 4'800));
}
