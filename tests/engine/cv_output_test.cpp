// SPDX-License-Identifier: AGPL-3.0-or-later

// CV outputs through the engine, observed through the loopback device: the CV
// level device's voltage as sample values (CV-1, CV-2, CV-4, CV-5, CV-7,
// CV-20, CV-21).

#include "output_tap.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/metronome.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using evenflow::engine::AudioBlock;
using evenflow::engine::AudioFormat;
using evenflow::engine::CvLevelDevice;
using evenflow::engine::DeviceId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::Problem;
using evenflow::engine::ProblemKind;
using evenflow::engine::Project;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_outputs;

namespace {

constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
constexpr std::uint32_t block_frames = 64;
// Main on outputs 0 and 1, then CV outputs on 2 and 3.
const AudioFormat format{.sample_rate = 48000.0,
                         .max_block_frames = block_frames,
                         .input_channels = 4,
                         .output_channels = 4};

// How many of the frames [from, to) of output `c` differ from `value`.
std::size_t count_not_equal(const Tap& tap, std::size_t c, std::size_t from, std::size_t to,
                            float value)
{
    std::size_t count = 0;
    for (std::size_t n = from; n < to; ++n) {
        if (tap.output(c, n) != value) {
            ++count;
        }
    }
    return count;
}

// A Project with an Audio Track, an Engine with CV outputs "Pitch" (channel 2,
// 10 V span) and "Mod" (channel 3, 1 V span), and the loopback device around
// it.
struct Rig {
    explicit Rig(const std::filesystem::path& folder = "cv-output-test")
        : project(folder, 1), track(project.add_audio_track("Audio"))
    {
        set_cv_outputs(engine, {{"Pitch", 2, 10.0}, {"Mod", 3, 1.0}});
    }
    ~Rig() { device.stop(); }

    // Runs until `frames` frames of output have come back through the loopback.
    void run(std::size_t frames) { device.step(frames + block_frames); }

    Project project;
    TrackId track;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device{tap, format};
};

} // namespace

TEST_CASE("The level reaches the CV output as the expected sample values",
          "[engine][CV-20][CV-5][CV-1][CV-2]")
{
    Rig rig;
    // The level is in volts across the output's span: 10 V span, 2.5 V is a
    // quarter of full scale; 1 V span, -0.5 V is minus a half.
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 2.5});
    const TrackId notes = rig.project.add_midi_track("Notes");
    (void)rig.project.add_device(notes, CvLevelDevice{.output = "Mod", .level_volts = -0.5});
    rig.engine.update(rig.project);

    // Not a multiple of the block size, so a block ends mid-run.
    rig.run(1000);
    for (std::size_t n = 0; n < 1000; ++n) {
        REQUIRE(rig.tap.output(2, n) == 0.25f);
        REQUIRE(rig.tap.output(3, n) == -0.5f);
        // Main's outputs carry audio, and nothing plays.
        REQUIRE(rig.tap.output(0, n) == 0.0f);
        REQUIRE(rig.tap.output(1, n) == 0.0f);
    }
}

TEST_CASE("A CV output nothing sends to sits at 0 V", "[engine][CV-20][CV-1]")
{
    Rig rig;
    // A device with no output, and one naming an output the settings do not
    // mark.
    (void)rig.project.add_device(rig.track,
                                 CvLevelDevice{.output = std::nullopt, .level_volts = 5.0});
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Unknown", .level_volts = 5.0});
    rig.engine.update(rig.project);
    rig.run(256);
    CHECK(count_not_equal(rig.tap, 2, 0, 256, 0.0f) == 0);
    CHECK(count_not_equal(rig.tap, 3, 0, 256, 0.0f) == 0);
}

TEST_CASE("A voltage beyond the span is clamped and the output shows it clips",
          "[engine][CV-4]")
{
    Rig rig;
    const DeviceId high =
        rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 15.0});
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Mod", .level_volts = -4.0});
    rig.engine.update(rig.project);
    CHECK_FALSE(rig.engine.cv_clipping(2)); // until the audio thread has it
    rig.run(256);
    CHECK(rig.engine.cv_clipping(2));
    CHECK(rig.engine.cv_clipping(3));
    CHECK_FALSE(rig.engine.cv_clipping(0));
    CHECK(count_not_equal(rig.tap, 2, 0, 256, 1.0f) == 0);
    CHECK(count_not_equal(rig.tap, 3, 0, 256, -1.0f) == 0);

    // The problem is posted once per output, for the status area (UI-22).
    std::vector<Problem> problems;
    while (const auto problem = rig.engine.pop_problem()) {
        problems.push_back(*problem);
    }
    REQUIRE(problems.size() == 2);
    CHECK(problems[0].kind == ProblemKind::cv_clipping);
    CHECK(problems[0].subject == 2);
    CHECK(problems[1].subject == 3);

    // Back within range: no longer clipping, and the value is exact. An edit
    // that leaves the other output clipping does not post it again.
    rig.project.set_device(rig.track, high, &CvLevelDevice::level_volts, -10.0);
    rig.engine.update(rig.project);
    rig.run(256);
    CHECK(count_not_equal(rig.tap, 2, 320, 512, -1.0f) == 0);
    CHECK_FALSE(rig.engine.cv_clipping(2));
    CHECK(rig.engine.cv_clipping(3));
    CHECK_FALSE(rig.engine.pop_problem().has_value());
}

TEST_CASE("CV is written with no smoothing: a new level steps at a block start",
          "[engine][CV-5]")
{
    Rig rig;
    const DeviceId device =
        rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 2.5});
    rig.engine.update(rig.project);
    rig.run(256);

    rig.project.set_device(rig.track, device, &CvLevelDevice::level_volts, 7.5);
    rig.engine.update(rig.project);
    rig.run(256);

    // 0.25 up to some block boundary, 0.75 from there on, nothing between.
    std::size_t step_at = 0;
    while (step_at < 512 && rig.tap.output(2, step_at) == 0.25f) {
        ++step_at;
    }
    CHECK(step_at >= 256);
    CHECK(step_at % block_frames == 0);
    CHECK(count_not_equal(rig.tap, 2, step_at, 512, 0.75f) == 0);
}

TEST_CASE("Devices sending to one output add their voltages", "[engine][CV-20]")
{
    Rig rig;
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 2.5});
    const TrackId notes = rig.project.add_midi_track("Notes");
    (void)rig.project.add_device(notes, CvLevelDevice{.output = "Pitch", .level_volts = 1.25});
    rig.engine.update(rig.project);
    rig.run(128);
    CHECK(count_not_equal(rig.tap, 2, 0, 128, 0.375f) == 0);
}

TEST_CASE("The span of a CV output scales the level", "[engine][CV-2]")
{
    Rig rig;
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 2.5});
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Mod", .level_volts = 0.5});
    rig.engine.update(rig.project);
    rig.run(128);
    CHECK(count_not_equal(rig.tap, 2, 0, 128, 0.25f) == 0);
    CHECK(count_not_equal(rig.tap, 3, 0, 128, 0.5f) == 0);

    // A new span recompiles the Project that was handed over; "Mod" is no
    // longer marked, so channel 3 is not CV and carries nothing.
    set_cv_outputs(rig.engine, {{"Pitch", 2, 5.0}});
    rig.run(128);
    CHECK(count_not_equal(rig.tap, 2, 192, 256, 0.5f) == 0);
    CHECK(count_not_equal(rig.tap, 3, 192, 256, 0.0f) == 0);
}

TEST_CASE("The CV device passes the track's audio through unchanged", "[engine][CV-21]")
{
    TempFolder sources;
    std::vector<float> left(500);
    std::vector<float> right(500);
    for (std::size_t n = 0; n < left.size(); ++n) {
        left[n] = 0.001f * static_cast<float>(n % 100) - 0.05f;
        right[n] = -left[n] * 0.5f;
    }
    const auto file = sources.write("tone.wav", float_wav_file(48000, {left, right}));

    // The same Project played with and without the device on the track.
    const auto play = [&](bool with_device) {
        TempFolder folder;
        Rig rig(folder.path());
        const auto clip = rig.project.import_audio_clip(rig.track, 0, file).id;
        rig.project.set_launch_quantization(LaunchQuantization::none());
        if (with_device) {
            (void)rig.project.add_device(rig.track,
                                         CvLevelDevice{.output = "Pitch", .level_volts = 3.0});
        }
        rig.engine.update(rig.project);
        REQUIRE(rig.engine.launch_clip(rig.track, clip));
        rig.run(640);
        return std::vector<std::vector<float>>{rig.tap.output(0), rig.tap.output(1),
                                               rig.tap.output(2)};
    };
    const auto plain = play(false);
    const auto with_cv = play(true);
    REQUIRE(std::any_of(plain[0].begin(), plain[0].end(), [](float v) { return v != 0.0f; }));
    CHECK(with_cv[0] == plain[0]);
    CHECK(with_cv[1] == plain[1]);
    CHECK(std::all_of(with_cv[2].begin(), with_cv[2].end(), [](float v) { return v == 0.3f; }));
}

TEST_CASE("Only CV is written to a CV output, whatever else is aimed at it",
          "[engine][CV-1][IO-4]")
{
    Rig rig;
    // The metronome clicks on channel 2, which the settings mark as CV.
    rig.engine.metronome().set_enabled(true);
    rig.engine.metronome().set_output(2);
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 2.5});
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.transport().play());
    rig.run(4800);
    CHECK(count_not_equal(rig.tap, 2, 0, 4800, 0.25f) == 0);
}

TEST_CASE("The engine refuses CV outputs it cannot honour", "[engine][CV-1][CV-2][IO-4]")
{
    Engine engine;
    // Main goes to the first two outputs (TRK-13): never CV.
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"Left", 0, 10.0}}), std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"Right", 1, 10.0}}), std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"A", 2, 0.0}}), std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"A", 2, -1.0}}), std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"A", 2, not_a_number}}), std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"A", 2, 10.0}, {"A", 3, 10.0}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"A", 2, 10.0}, {"B", 2, 10.0}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"", 2, 10.0}}), std::invalid_argument);
    CHECK_NOTHROW(set_cv_outputs(engine, {{"A", 2, 10.0}, {"B", 3, 1.0}}));
    CHECK_NOTHROW(set_cv_outputs(engine, {}));
}

TEST_CASE("The first outputs can be CV once Main goes elsewhere", "[engine][CV-1][TRK-13]")
{
    Rig rig;
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 2.5});
    rig.engine.update(rig.project);
    // Main takes the CV output's channel and gives it its own, in one go.
    set_outputs(rig.engine, {2, 3}, {{"Pitch", 0, 10.0}});
    CHECK(rig.engine.connections().main == evenflow::engine::MainOutputs{2, 3});
    rig.run(128);
    CHECK(count_not_equal(rig.tap, 0, 0, 128, 0.25f) == 0);
    for (const std::size_t c : {1u, 2u, 3u}) {
        CHECK(count_not_equal(rig.tap, c, 0, 128, 0.0f) == 0);
    }

    // Neither may take the other's channel, and nothing changes when asked to.
    CHECK_THROWS_AS(set_outputs(rig.engine, {0, 1}, {{"Pitch", 0, 10.0}}), std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(rig.engine, {{"Pitch", 3, 10.0}}), std::invalid_argument);
    CHECK_THROWS_AS(set_outputs(rig.engine, {4, 5}, {{"Pitch", 4, 10.0}}), std::invalid_argument);
    CHECK(rig.engine.connections().main == evenflow::engine::MainOutputs{2, 3});
}

TEST_CASE("After the engine stops, CV outputs read 0 V at once", "[engine][CV-7]")
{
    Engine engine;
    Tap tap(engine);
    Project project("cv-output-test", 1);
    const TrackId track = project.add_audio_track("Audio");
    (void)project.add_device(track, CvLevelDevice{.output = "Pitch", .level_volts = 5.0});
    set_cv_outputs(engine, {{"Pitch", 2, 10.0}});
    engine.update(project);

    std::vector<std::vector<float>> storage(4, std::vector<float>(block_frames, -7.0f));
    std::vector<float*> outputs;
    for (auto& channel : storage) {
        outputs.push_back(channel.data());
    }
    const std::vector<const float*> inputs(4, storage[0].data());
    const AudioBlock block{.inputs = inputs, .outputs = outputs, .frames = block_frames};

    tap.prepare(format);
    tap.process(block);
    // Held while the engine runs.
    CHECK(storage[2].front() == 0.5f);
    CHECK(storage[2].back() == 0.5f);

    // A device that calls once more after release() gets silence on every
    // output, CV included.
    tap.release();
    for (auto& channel : storage) {
        std::fill(channel.begin(), channel.end(), -7.0f);
    }
    tap.process(block);
    for (const auto& channel : storage) {
        CHECK(std::all_of(channel.begin(), channel.end(), [](float v) { return v == 0.0f; }));
    }

    // Prepared again, it holds the level again.
    tap.prepare(format);
    tap.process(block);
    CHECK(storage[2].back() == 0.5f);
}

// ---- Two-point calibration (CV-3) -------------------------------------------

TEST_CASE("Two readings give the offset and gain", "[engine][CV-3]")
{
    using evenflow::engine::CvCalibration;
    using evenflow::engine::derive_cv_calibration;

    // An output that really gives 0.1 V + 0.98 times what it is asked for.
    const auto found = derive_cv_calibration({0.0, 0.1}, {4.5, 0.1 + 0.98 * 4.5});
    REQUIRE(found);
    CHECK(found->offset_volts == Catch::Approx(0.1));
    CHECK(found->gain == Catch::Approx(0.98));

    // A perfect output reads what it was held at.
    CHECK(derive_cv_calibration({0.0, 0.0}, {5.0, 5.0}) == CvCalibration{});
    // The points need not be 0 V and high.
    const auto other = derive_cv_calibration({1.0, 1.0}, {-1.0, -1.0});
    REQUIRE(other);
    CHECK(other->gain == 1.0);

    // What cannot be corrected for gives nothing.
    CHECK_FALSE(derive_cv_calibration({1.0, 1.0}, {1.0, 2.0}));
    CHECK_FALSE(derive_cv_calibration({0.0, 1.0}, {5.0, 1.0}));  // gain 0
    CHECK_FALSE(derive_cv_calibration({0.0, 1.0}, {5.0, -1.0})); // gain < 0
    CHECK_FALSE(derive_cv_calibration({0.0, not_a_number}, {5.0, 5.0}));
}

TEST_CASE("The default test levels fit the span", "[engine][CV-3]")
{
    using evenflow::engine::default_cv_test_levels;
    CHECK(default_cv_test_levels(10.0).low_volts == 0.0);
    CHECK(default_cv_test_levels(10.0).high_volts == 5.0);
    // The lesser of +5 V and 90 % of the span.
    CHECK(default_cv_test_levels(2.0).high_volts == Catch::Approx(1.8));
    CHECK(default_cv_test_levels(5.0).high_volts == Catch::Approx(4.5));
}

TEST_CASE("A calibrated output writes the corrected sample values", "[engine][CV-3]")
{
    Rig rig;
    // "Pitch" really produces 0.2 V + 0.9 times what it is asked for; "Mod"
    // is not calibrated.
    set_cv_outputs(rig.engine, {{"Pitch", 2, 10.0, {0.2, 0.9}, std::nullopt}, {"Mod", 3, 1.0}});
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 2.0});
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Mod", .level_volts = 0.5});
    rig.engine.update(rig.project);
    rig.run(300);

    // Asking for 2 V needs (2 - 0.2) / 0.9 = 2 V commanded, which is 0.2 of
    // full scale; the uncalibrated output is as before.
    const float expected = static_cast<float>((2.0 - 0.2) / 0.9 / 10.0);
    CHECK(count_not_equal(rig.tap, 2, 0, 300, expected) == 0);
    CHECK(count_not_equal(rig.tap, 3, 0, 300, 0.5f) == 0);

    // Another calibration moves the sample for the same request.
    set_cv_outputs(rig.engine, {{"Pitch", 2, 10.0, {-0.5, 1.25}, std::nullopt}, {"Mod", 3, 1.0}});
    rig.run(300);
    const float shifted = static_cast<float>((2.0 + 0.5) / 1.25 / 10.0);
    CHECK(count_not_equal(rig.tap, 2, 448, 600, shifted) == 0);
}

TEST_CASE("Calibration that pushes the output past its span clips", "[engine][CV-3][CV-4]")
{
    Rig rig;
    // Asking for 9.5 V from an output that gives only 0.8 of what it is asked
    // needs 11.875 V.
    set_cv_outputs(rig.engine, {{"Pitch", 2, 10.0, {0.0, 0.8}, std::nullopt}});
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 9.5});
    rig.engine.update(rig.project);
    rig.run(256);
    CHECK(rig.engine.cv_clipping(2));
    CHECK(count_not_equal(rig.tap, 2, 0, 256, 1.0f) == 0);
}

TEST_CASE("A test level is held raw, whatever the Project asks", "[engine][CV-3]")
{
    Rig rig;
    set_cv_outputs(rig.engine, {{"Pitch", 2, 10.0, {0.2, 0.9}, std::nullopt}});
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Pitch", .level_volts = 2.0});
    rig.engine.update(rig.project);

    rig.engine.hold_cv_test_level("Pitch", 5.0);
    rig.run(300);
    CHECK(count_not_equal(rig.tap, 2, 0, 300, 0.5f) == 0); // no correction

    rig.engine.hold_cv_test_level("Pitch", std::nullopt);
    rig.run(300);
    const float corrected = static_cast<float>((2.0 - 0.2) / 0.9 / 10.0);
    CHECK(count_not_equal(rig.tap, 2, 448, 600, corrected) == 0);

    CHECK_THROWS_AS(rig.engine.hold_cv_test_level("Nowhere", 1.0), std::invalid_argument);
    CHECK_THROWS_AS(rig.engine.hold_cv_test_level("Pitch", not_a_number), std::invalid_argument);
    // A test level beyond the span clamps.
    rig.engine.hold_cv_test_level("Pitch", -20.0);
    rig.run(300);
    CHECK(count_not_equal(rig.tap, 2, 780, 880, -1.0f) == 0);
}

TEST_CASE("A calibration without a positive gain is refused", "[engine][CV-3]")
{
    Engine engine;
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"A", 2, 10.0, {0.0, 0.0}, std::nullopt}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"A", 2, 10.0, {0.0, -1.0}, std::nullopt}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(set_cv_outputs(engine, {{"A", 2, 10.0, {not_a_number, 1.0}, std::nullopt}}),
                    std::invalid_argument);
}
