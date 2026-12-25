// SPDX-License-Identifier: AGPL-3.0-or-later

// The settings of what is cabled to the audio device: Hardware CV ins, the clock of the modular and
// Outboards.

#include <evenflow/app/audio_settings.hpp>
#include <evenflow/app/cv_input_flows.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using namespace evenflow::app;
using Catch::Matchers::WithinAbs;
using evenflow::engine::CvInputPasses;

TEST_CASE("An input is calibrated by two voltages that are plugged in", "[app][CV-36]")
{
    double plugged = 0.02;
    CvInputCalibrationFlow flow([&plugged] { return 0.1 + 0.97 * plugged; });
    CHECK_FALSE(flow.enter_voltage(std::numeric_limits<double>::quiet_NaN()));
    REQUIRE(flow.enter_voltage(0.02));
    CHECK(flow.step() == CvInputCalibrationFlow::Step::second);
    CHECK_FALSE(flow.enter_voltage(5.0)); // the same is still plugged in
    CHECK_FALSE(flow.result());
    plugged = 5.05;
    REQUIRE(flow.enter_voltage(5.05));
    REQUIRE(flow.step() == CvInputCalibrationFlow::Step::done);
    CHECK_THAT(flow.result()->offset_volts, WithinAbs(0.1, 1e-9));
    CHECK_THAT(flow.result()->gain, WithinAbs(0.97, 1e-9));

    // With it the input tells what is plugged in.
    evenflow::engine::CvInput input{.name = "In", .calibration = *flow.result()};
    CHECK_THAT(input.volts((0.1 + 0.97 * 3.0) / 10.0), WithinAbs(3.0, 1e-9));
}

TEST_CASE("The test tells an input that holds a voltage from one that does not", "[app][CV-38]")
{
    // The voltage comes after a second, and leaks away in `lasts` seconds, if it does.
    const auto run = [](double volts, double lasts) {
        CvPassesTest test;
        for (int n = 0; n < 400 && !test.left(); ++n) {
            const double now = 100.0 + 0.05 * n;
            const double since = now - 101.0;
            CHECK(test.has_come() == (since > 0.0));
            test.hear(since >= 0.0 ? 0.02 + volts * std::exp(-since / lasts) : 0.02, now);
        }
        return test;
    };
    const CvPassesTest steady = run(5.0, 1.0e9);
    CHECK(steady.result() == CvInputPasses::steady_voltages);
    CHECK(*steady.left() > 0.99);
    CHECK(run(-3.0, 1.0e9).result() == CvInputPasses::steady_voltages);
    const CvPassesTest changes = run(5.0, 0.06);
    CHECK(changes.result() == CvInputPasses::changes_only);
    CHECK(*changes.left() < 0.01);
    CHECK(run(5.0, 20.0).result() == CvInputPasses::changes_only);

    CvPassesTest nothing;
    for (int n = 0; n < 1000; ++n) {
        nothing.hear(0.01 * (n % 3), 0.05 * n);
    }
    CHECK_FALSE(nothing.has_come());
    CHECK_FALSE(nothing.result());
}

TEST_CASE("Outboards are kept in the settings, and take the round trip of their inputs",
          "[app][LAT-9][LAT-10][PRJ-5]")
{
    AudioSettings settings;
    settings.inputs.set_count(4, "In");
    settings.outputs.set_count(6, "Out");
    settings.midi_outputs = {"Synth"};
    settings.outboards = {{.name = "Modular\t1",
                           .outputs = {2, 3, 17},
                           .midi_outputs = {"Synth", "Gone"},
                           .inputs = {1, 2},
                           .in_time = true,
                           .own_ms = 1.5},
                          {.name = "Reverb",
                           .outputs = {4},
                           .midi_outputs = {},
                           .inputs = {},
                           .in_time = false,
                           .own_ms = -20.0}};
    CHECK_FALSE(settings.problem());
    const auto at = settings.outboards_at(48'000.0, [](std::size_t input) {
        return static_cast<std::int64_t>(500 + input);
    });
    REQUIRE(at.size() == 2);
    CHECK(at[0].outputs == std::vector<std::uint32_t>{2, 3});
    CHECK(at[0].midi_outputs == std::vector<std::string>{"Synth"});
    CHECK(at[0].trip_frames == 502 + 72);
    CHECK_FALSE(at[1].in_time);
    CHECK(at[1].trip_frames == 0);

    std::string error;
    const auto read = audio_settings_from_text(to_text(settings), &error);
    INFO(error);
    REQUIRE(read);
    CHECK(*read == settings);

    settings.outboards[1].outputs = {3};
    CHECK(settings.problem());
    settings.outboards[1].outputs = {4};
    settings.outboards[1].own_ms = 101.0;
    CHECK(settings.problem());
    settings.outboards[1] = {.name = "Modular\t1", .outputs = {}, .midi_outputs = {}, .inputs = {}};
    CHECK(settings.problem());
}

TEST_CASE("Hardware CV ins are kept in the settings, with their span, what they pass and their "
          "calibration",
          "[app][CV-36][CV-38][SYNC-17][PRJ-5]")
{
    AudioSettings settings;
    settings.device = "Interface";
    settings.inputs.set_count(4, "In");
    REQUIRE(settings.inputs.mark_cv(3, 5.0));
    REQUIRE(settings.inputs.mark_cv(1));
    settings.inputs.set_cv_passes(3, CvInputPasses::changes_only);
    REQUIRE(settings.inputs.mark_cv(3, 6.0)); // which it still passes
    settings.outputs.set_count(4, "In"); // of the same names
    REQUIRE(settings.outputs.mark_cv(3));
    const std::string name = settings.inputs.names()[3];
    REQUIRE(settings.set_cv_input_calibration(name, {.offset_volts = 0.1, .gain = 0.9}));
    REQUIRE(settings.set_cv_calibration(name, {.offset_volts = -0.1, .gain = 1.1}));
    CHECK_FALSE(settings.set_cv_input_calibration(name, {.gain = 0.0}));
    CHECK_FALSE(settings.problem());

    const auto inputs = settings.cv_inputs();
    REQUIRE(inputs.size() == 2);
    CHECK(inputs[0].channel == 1);
    CHECK(inputs[0].passes == CvInputPasses::steady_voltages);
    CHECK(inputs[1].span_volts == 6.0);
    CHECK(inputs[1].passes == CvInputPasses::changes_only);
    CHECK(inputs[1].calibration.gain == 0.9);
    CHECK(settings.cv_outputs()[0].calibration.gain == 1.1);
    CHECK(settings.hardware_inputs().size() == 2); // the others

    CHECK_FALSE(settings.clock_source());
    settings.cv_clock = AudioSettings::CvClock{
        .clock = 1, .pulses = 24, .reset = 3, .run = 0, .starts = true, .offset_ms = -1.5};
    const auto clock = settings.clock_source();
    REQUIRE(clock);
    CHECK(clock->clock == settings.inputs.names()[1]);
    CHECK(clock->reset == name);
    CHECK(clock->run.empty()); // which is an input for sound
    CHECK(clock->offset_ms == -1.5);
    settings.cv_clock->pulses = 5;
    CHECK(settings.problem());
    settings.cv_clock->pulses = 24;

    std::string error;
    const auto read = audio_settings_from_text(to_text(settings), &error);
    INFO(error);
    REQUIRE(read);
    CHECK(*read == settings);
}
