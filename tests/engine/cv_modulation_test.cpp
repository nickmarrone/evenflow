// SPDX-License-Identifier: AGPL-3.0-or-later

// An LFO driving a CV level device, observed through the loopback device
// (CV-4, CV-5, CV-20, MOD-1, MOD-12, MOD-13, acceptance scenario 4).

#include "output_tap.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::float_wav_file;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;

namespace {

constexpr double sample_rate = 48000.0;
constexpr std::uint32_t block_frames = 64;
constexpr double span = 10.0;
// Main on outputs 0 and 1, then CV outputs on 2 and 3.
const AudioFormat format{.sample_rate = sample_rate,
                         .max_block_frames = block_frames,
                         .input_channels = 4,
                         .output_channels = 4};

// One sine LFO's output at frame `n` counted from when it started.
double sine(double rate_hz, std::size_t n)
{
    return std::sin(2.0 * std::numbers::pi * rate_hz * static_cast<double>(n) / sample_rate);
}

// An LFO is worked out every 16 frames and goes straight in between (TOOL-38): how far that
// may be from its curve, in volts.
constexpr double straight = 5e-4;

// A Project with an Audio Track that holds an LFO, an Engine with CV outputs
// "Pitch" (channel 2) and "Mod" (channel 3), each with a 10 V span, and the
// loopback device around it.
struct Rig {
    explicit Rig(double rate_hz, CvCalibration calibration = {})
        : track(project.add_audio_track("Audio")), lfo(project.add_lfo(track))
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_lfo_rate(lfo, rate_hz);
        set_cv_outputs(engine, {{"Pitch", 2, span}, {"Mod", 3, span, calibration}});
    }
    ~Rig() { device.stop(); }

    DeviceId level(double volts)
    {
        return project.add_device(track, CvLevelDevice{.output = "Mod", .level_volts = volts});
    }
    AmountId map(DeviceId to, double strength)
    {
        return project.add_offset(lfo, CvLevelDestination{to}, strength);
    }
    // Runs until `frames` more frames of output have come back.
    void run(std::size_t frames)
    {
        device.step(frames + (ran == 0 ? block_frames : 0));
        ran += frames;
    }
    // The voltage "Mod" carried at a frame.
    [[nodiscard]] double volts(std::size_t frame) const
    {
        return static_cast<double>(tap.output(3, frame)) * span;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId track;
    ModulatorId lfo;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device{tap, format};
    std::size_t ran = 0;
};

} // namespace

TEST_CASE("One LFO drives a track's volume and a CV output at once, the CV in the LFO's shape",
          "[engine][CV-20][CV-5][MOD-13][MOD-2][TEST-2][LFO-1][acceptance][scenario-4]")
{
    // Acceptance scenario 4, its volume and CV output.
    Rig rig(5.0);
    TempFolder sources;
    const auto file =
        sources.write("level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    const ClipId clip = rig.project.import_audio_clip(rig.track, 0, file).id;
    rig.project.set_track_volume(rig.track, -6.0);
    (void)rig.project.add_offset(rig.lfo, TrackVolumeDestination{rig.track}, 0.3);
    (void)rig.map(rig.level(1.0), 0.2);
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    // A whole cycle, and not a whole number of blocks.
    rig.run(10000);

    const double travel = volume_travel(-6.0);
    for (std::size_t n = 0; n < 10000; ++n) {
        INFO("frame " << n);
        // A fifth of the range, which is 20 V wide, either way of 1 V: within
        // 0.1 % of the span, and in fact as near as a sample can say it.
        const double expected = 1.0 + 0.2 * 2.0 * span * sine(5.0, n);
        REQUIRE(std::abs(rig.volts(n) - expected) < 0.001 * span);
        REQUIRE(rig.volts(n) == Approx(expected).margin(straight));
        const double gain = volume_gain_at(travel + 0.3 * sine(5.0, n));
        REQUIRE(static_cast<double>(rig.tap.output(0, n))
                == Approx(0.5 * pan_gains(0.0).left * gain).margin(5e-5));
        // Nothing sends to the other output.
        REQUIRE(rig.tap.output(2, n) == 0.0f);
    }
    CHECK_FALSE(rig.engine.cv_clipping(3));
}

TEST_CASE("An LFO at audio rate reaches the CV output sample by sample",
          "[engine][MOD-13][CV-5]")
{
    Rig rig(400.0);
    (void)rig.map(rig.level(0.0), 0.5);
    rig.engine.update(rig.project);
    rig.run(1000);
    for (std::size_t n = 0; n < 1000; ++n) {
        INFO("frame " << n);
        REQUIRE(rig.volts(n) == Approx(span * sine(400.0, n)).margin(straight));
    }
}

TEST_CASE("The modulated voltage goes through the output's calibration", "[engine][CV-3][MOD-13]")
{
    const CvCalibration calibration{.offset_volts = 0.25, .gain = 0.95};
    Rig rig(20.0, calibration);
    (void)rig.map(rig.level(-2.0), 0.1);
    rig.engine.update(rig.project);
    rig.run(3000);
    for (std::size_t n = 0; n < 3000; ++n) {
        // What the output really gives is what was asked for.
        const double given = calibration.offset_volts + calibration.gain * rig.volts(n);
        INFO("frame " << n);
        REQUIRE(given == Approx(-2.0 + 2.0 * sine(20.0, n)).margin(straight));
    }
}

TEST_CASE("The engine tells the voltage at each CV output now, with its calibration",
          "[engine][UI-59][CV-3]")
{
    const CvCalibration calibration{.offset_volts = 0.25, .gain = 0.95};
    Rig rig(20.0, calibration);
    CHECK_FALSE(rig.engine.cv_volts(3)); // nothing plays yet
    (void)rig.level(-2.0);
    rig.engine.update(rig.project);
    rig.run(3000);
    REQUIRE(rig.engine.cv_volts(3));
    CHECK(*rig.engine.cv_volts(3) == Approx(-2.0).margin(1e-5));
    CHECK_FALSE(rig.engine.cv_volts(0)); // not a CV output

    // Modulated, that of the last frame rendered.
    Rig moving(20.0, calibration);
    (void)moving.map(moving.level(-2.0), 0.1);
    moving.engine.update(moving.project);
    moving.run(3000);
    const std::size_t last = moving.tap.heard[3].size() - 1;
    CHECK(*moving.engine.cv_volts(3) == Approx(-2.0 + 2.0 * sine(20.0, last)).margin(5e-4));
}

TEST_CASE("An LFO that asks a CV output for too much is clamped, and the output shows it clips",
          "[engine][CV-4][MOD-1]")
{
    Rig rig(10.0);
    const DeviceId device = rig.level(6.0);
    const AmountId amount = rig.map(device, 0.15); // 3 V either way: it fits
    rig.engine.update(rig.project);
    rig.run(4800);
    CHECK_FALSE(rig.engine.cv_clipping(3));
    CHECK_FALSE(rig.engine.pop_problem());

    rig.project.set_amount_strength(amount, 0.4); // 8 V either way: up to 14 V
    rig.engine.update(rig.project);
    rig.run(9600);
    std::size_t at_top = 0;
    for (std::size_t n = 4800 + 2400; n < 4800 + 9600; ++n) {
        INFO("frame " << n);
        const double asked = 6.0 + 8.0 * sine(10.0, n);
        REQUIRE(rig.volts(n) == Approx(std::min(asked, span)).margin(straight));
        if (rig.tap.output(3, n) == 1.0f) {
            ++at_top;
        }
    }
    CHECK(at_top > 1000);
    CHECK(rig.engine.cv_clipping(3));
    CHECK(rig.engine.cv_level_clipping(device));
    CHECK_FALSE(rig.engine.cv_clipping(2));
    CHECK_FALSE(rig.engine.cv_level_clipping(DeviceId{999}));
    const std::optional<Problem> problem = rig.engine.pop_problem();
    REQUIRE(problem);
    CHECK(problem->kind == ProblemKind::cv_clipping);
    CHECK(problem->subject == 3);
    CHECK_FALSE(rig.engine.pop_problem()); // said once

    // Turned down again, it stops showing.
    rig.project.set_amount_strength(amount, 0.1);
    rig.engine.update(rig.project);
    rig.run(24000);
    CHECK_FALSE(rig.engine.cv_clipping(3));
    CHECK_FALSE(rig.engine.cv_level_clipping(device));
}

TEST_CASE("A modulated level adds to another device's on the same output",
          "[engine][CV-20][CV-4][MOD-13]")
{
    Rig rig(50.0);
    const DeviceId moving = rig.level(1.0);
    (void)rig.level(2.5);
    (void)rig.map(moving, 0.1);
    rig.engine.update(rig.project);
    rig.run(2000);
    for (std::size_t n = 0; n < 2000; ++n) {
        INFO("frame " << n);
        REQUIRE(rig.volts(n) == Approx(3.5 + 2.0 * sine(50.0, n)).margin(straight));
    }
}

TEST_CASE("The LFO goes on through an edit, and a new level is there at once",
          "[engine][MOD-13][CV-5][RT-2]")
{
    Rig rig(7.0);
    const DeviceId device = rig.level(1.0);
    (void)rig.map(device, 0.1);
    rig.engine.update(rig.project);
    rig.run(1024);
    rig.project.change_device<CvLevelDevice>(
        rig.track, device, [](CvLevelDevice& level) { level.level_volts = -3.0; });
    rig.engine.update(rig.project);
    rig.run(1024);
    // The frames that had yet to come back from before the edit are the last
    // block's: the new level starts on a block, and on one frame.
    std::size_t changed = 0;
    for (std::size_t n = 0; n < 2048; ++n) {
        const double base = rig.volts(n) - 2.0 * sine(7.0, n);
        INFO("frame " << n);
        if (changed == 0 && base < 0.0) {
            changed = n;
        }
        REQUIRE(base == Approx(changed == 0 ? 1.0 : -3.0).margin(straight));
    }
    CHECK(changed % block_frames == 0);
    CHECK(changed >= 1024);
    CHECK(changed <= 1024 + block_frames);
}

TEST_CASE("An Amount taken off a CV level fades out, and the level is exact again",
          "[engine][MOD-12][CV-5][RT-2]")
{
    Rig rig(1.0);
    const AmountId amount = rig.map(rig.level(2.5), 0.25);
    rig.engine.update(rig.project);
    rig.run(12032); // a quarter of a cycle, to the top of the swing
    rig.project.remove_amount(amount);
    rig.engine.update(rig.project);
    rig.run(9600);
    CHECK(rig.volts(12000) == Approx(7.5).margin(1e-3));
    double step = 0.0;
    for (std::size_t n = 12001; n < 12032 + 9600; ++n) {
        step = std::max(step, std::abs(rig.volts(n) - rig.volts(n - 1)));
    }
    CHECK(step < 0.05);
    CHECK(rig.tap.output(3, 12032 + 9599) == 0.25f);

    // The next edit finds it like any level that nothing moves.
    rig.project.rename_track(rig.track, "Renamed");
    rig.engine.update(rig.project);
    rig.run(1000);
    for (std::size_t n = rig.ran - 1000; n < rig.ran; ++n) {
        REQUIRE(rig.tap.output(3, n) == 0.25f);
    }
}

TEST_CASE("The modulated level can be read in volts", "[engine][MOD-6][CV-20]")
{
    Rig rig(5.0);
    const DeviceId moving = rig.level(1.0);
    const DeviceId still = rig.level(0.0);
    (void)rig.map(moving, 0.1);
    CHECK(rig.engine.modulated(CvLevelDestination{moving}) == std::nullopt);
    rig.engine.update(rig.project);
    rig.run(2048);
    const std::optional<double> level = rig.engine.modulated(CvLevelDestination{moving});
    REQUIRE(level);
    // The last frame run: the loopback is a block behind.
    CHECK(*level == Approx(1.0 + 2.0 * sine(5.0, 2048 + block_frames - 1)).margin(1e-5));
    CHECK(rig.engine.modulated(CvLevelDestination{still}) == std::nullopt);
    CHECK(rig.engine.modulated(CvLevelDestination{DeviceId{999}}) == std::nullopt);
}

TEST_CASE("A test level is held raw while an LFO drives the output", "[engine][CV-3][MOD-13]")
{
    Rig rig(50.0);
    set_cv_outputs(rig.engine, {CvOutput{"Mod", 3, span, {.offset_volts = 1.0, .gain = 1.0}, 2.5}});
    (void)rig.map(rig.level(6.0), 1.0);
    rig.engine.update(rig.project);
    rig.run(2000);
    for (std::size_t n = 0; n < 2000; ++n) {
        REQUIRE(rig.tap.output(3, n) == 0.25f);
    }
    CHECK_FALSE(rig.engine.cv_clipping(3));
}

TEST_CASE("A Range mapping sets a CV level in volts, and another device still adds to it",
          "[engine][MOD-3][CV-20]")
{
    Rig rig(50.0);
    const DeviceId device = rig.level(-12.0); // beyond the span, and set aside
    (void)rig.level(1.0);
    rig.project.set_amount_range(rig.map(device, 0.5), 0.0, 5.0);
    rig.engine.update(rig.project);
    rig.run(4800);
    for (std::size_t n = 0; n < 4800; ++n) {
        INFO("frame " << n);
        REQUIRE(rig.volts(n) == Approx(1.0 + 2.5 * (sine(50.0, n) + 1.0)).margin(straight));
    }
    CHECK_FALSE(rig.engine.pop_problem());
    CHECK_FALSE(rig.engine.cv_level_clipping(device));
}
