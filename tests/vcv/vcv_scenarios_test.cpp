// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios 5 and 6 (docs/spec/m1/11-acceptance.md) and 61
// (docs/spec/m4/10-acceptance.md), played into VCV Rack: a calibrated chord, ten minutes of a
// clocked sequencer, and a patch of CV modules. They are VCV
// Rack tests (TEST-3) and skip where those do. See vcv_harness.hpp.

#include "../engine/output_tap.hpp"
#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"
#include "../support/patch_of_modules.hpp"
#include "vcv_rig.hpp"

#include <evenflow/app/voice_tuner.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

namespace engine = evenflow::engine;
using namespace evenflow::test::vcv;
using std::chrono::seconds;
using evenflow::test::set_cv_outputs;

constexpr std::size_t second_frames = 48'000;
// At 120 BPM.
constexpr std::size_t beat_frames = second_frames / 2;

// The first frame at or after `from` at which `samples` reaches `volts`.
std::optional<std::size_t> first_above(const std::vector<float>& samples, double volts,
                                       std::size_t from = 0)
{
    const auto level = static_cast<float>(volts / engine::default_cv_span_volts);
    for (std::size_t n = from; n < samples.size(); ++n) {
        if (samples[n] >= level) {
            return n;
        }
    }
    return std::nullopt;
}

// The frequency of a steady sine in frames [from, to): the rising zero
// crossings, placed between samples, from the first to the last.
double frequency_of(const std::vector<float>& samples, std::size_t from, std::size_t to)
{
    std::optional<double> first;
    double last = 0.0;
    std::size_t periods = 0;
    for (std::size_t n = from + 1; n < to; ++n) {
        const auto before = static_cast<double>(samples[n - 1]);
        const auto now = static_cast<double>(samples[n]);
        if (before < 0.0 && now >= 0.0) {
            last = static_cast<double>(n - 1) + before / (before - now);
            if (first) {
                ++periods;
            } else {
                first = last;
            }
        }
    }
    return periods == 0 ? 0.0
                        : static_cast<double>(periods) * static_cast<double>(second_frames)
                              / (last - *first);
}

double cents_between(double measured, double expected)
{
    return 1200.0 * std::log2(measured / expected);
}

double note_hertz(int note)
{
    return 440.0 * std::exp2((note - 69) / 12.0);
}

} // namespace

// The patch, tests/vcv/calibrated_chord.json, is an interface that is off and four
// oscillators behind it. Each pitch output goes through a gain of its own (0.97,
// 0.985, 0.94, 0.99) and has a voltage of its own added (0.05, -0.03, 0.12,
// -0.08 V) before it reaches its oscillator. What the oscillators get also comes
// back, as a meter would read it, and so do the gates and Main's left side.
TEST_CASE("A calibrated chord plays in tune in Rack, with its gates on the audio click",
          "[vcv][chord][TEST-3][CV-3][CV-6][CV-10][CV-11][CV-13][acceptance][scenario-5]")
{
    // Acceptance scenario 5.
    constexpr std::size_t voices = 4;
    constexpr std::array<int, voices> chord{48, 64, 67, 82};
    // The app's outputs, after Main: the pitches, then the gates.
    constexpr std::uint32_t first_pitch = 2;
    constexpr std::uint32_t first_gate = 6;
    // What comes back.
    constexpr std::uint32_t oscillators_in = 0;
    constexpr std::uint32_t gates_in = 4;
    constexpr std::uint32_t click_in = 8;
    constexpr std::uint32_t meters_in = 9;

    try {
        Rig rig("calibrated_chord.json", 16);
        REQUIRE(rig.app.sample_rate() == static_cast<double>(second_frames));
        engine::Engine& engine = rig.app.engine();
        const evenflow::test::TempFolder folder;

        // A chord of four notes held for four beats from the second beat on, and
        // a click on that beat, launched together.
        engine::Project project(folder.path() / "project", 1);
        project.set_launch_quantization(engine::LaunchQuantization::none());
        const engine::TrackId synth = project.add_midi_track("Voices");
        engine::PitchGateDevice device;
        device.voices.clear();
        std::vector<engine::CvOutput> outputs;
        for (std::uint32_t v = 0; v < voices; ++v) {
            const std::string number = std::to_string(v + 1);
            device.voices.push_back({.pitch = "Pitch " + number, .gate = "Gate " + number});
            outputs.emplace_back("Pitch " + number, first_pitch + v);
            outputs.emplace_back("Gate " + number, first_gate + v);
        }
        (void)project.add_device(synth, device);
        (void)project.create_midi_clip(synth, 0);
        for (const int pitch : chord) {
            project.add_midi_note(project.clip_at(synth, 0),
                                  {.pitch = static_cast<std::uint8_t>(pitch),
                                   .start = engine::ticks_per_quarter_note,
                                   .length = 4 * engine::ticks_per_quarter_note});
        }
        std::vector<float> click(8 * beat_frames, 0.0f);
        std::fill_n(click.begin() + static_cast<std::ptrdiff_t>(beat_frames), 480, 0.9f);
        const engine::TrackId audio = project.add_audio_track("Click");
        (void)project.import_audio_clip(
            audio, 0,
            folder.write("click.wav", evenflow::test::float_wav_file(second_frames, {click})));
        set_cv_outputs(engine, outputs);
        engine.update(project);

        // Calibrate each pitch output as a user with a meter would (CV-3).
        const auto read_at = [&](const engine::CvOutput& output, double volts) {
            engine.hold_cv_test_level(output.name, volts);
            REQUIRE(rig.app.wait_frames(8'192, seconds(10)));
            return engine::CvCalibrationPoint{
                .held_volts = volts,
                .read_volts = rig.app.read_volts(meters_in + output.channel - first_pitch)};
        };
        for (engine::CvOutput& output : outputs) {
            if (output.channel >= first_gate) {
                continue;
            }
            const engine::CvTestLevels levels = engine::default_cv_test_levels(output.span_volts);
            const auto low = read_at(output, levels.low_volts);
            const auto high = read_at(output, levels.high_volts);
            engine.hold_cv_test_level(output.name, std::nullopt);
            const auto calibration = engine::derive_cv_calibration(low, high);
            REQUIRE(calibration.has_value());
            // The patch is off by far more than the cent asked for, so a chord
            // in tune shows that the calibration was used.
            CHECK(std::fabs(calibration->offset_volts) > 0.02);
            CHECK(calibration->gain < 0.995);
            output.calibration = *calibration;
        }
        set_cv_outputs(engine, outputs);

        rig.app.record(3 * second_frames);
        REQUIRE(engine.launch_scene(project.scenes()[0].id));
        REQUIRE(rig.app.wait_recorded(seconds(30)));

        const auto clicked = first_above(rig.app.recorded(click_in), 3.0);
        INFO(rig.rack.log_tail());
        REQUIRE(clicked.has_value());
        std::vector<double> heard;
        for (std::uint32_t v = 0; v < voices; ++v) {
            INFO("voice " << v + 1);
            const auto gate = first_above(rig.app.recorded(gates_in + v), 2.5);
            REQUIRE(gate.has_value());
            INFO("gate at " << *gate << ", click at " << *clicked);
            CHECK(std::max(*gate, *clicked) - std::min(*gate, *clicked) <= 1);
            // A tenth of a second after the gate, for a second and a half.
            const std::size_t from = *gate + second_frames / 10;
            heard.push_back(frequency_of(rig.app.recorded(oscillators_in + v), from,
                                         from + 3 * beat_frames));
        }
        // Whichever voice took which note.
        std::sort(heard.begin(), heard.end());
        for (std::size_t n = 0; n < voices; ++n) {
            const double expected = note_hertz(chord[n]);
            INFO("note " << chord[n] << ": " << heard[n] << " Hz, for " << expected << " Hz, "
                         << cents_between(heard[n], expected) << " cents off");
            CHECK(std::fabs(cents_between(heard[n], expected)) < 1.0);
        }
        CHECK(rig.rack.stop());
    } catch (const Unavailable& reason) {
        SKIP(reason.what());
    }
}

// The same patch, whose outputs and oscillators are off by more than a semitone at the
// ends, tuned without calibrating anything (CV-35).
TEST_CASE("Rack's oscillators are tuned to within 2 cents over their range",
          "[vcv][tuner][TEST-3][TEST-22][TUN-9][CV-35][acceptance][scenario-57]")
{
    constexpr std::array<double, 4> gains{0.97, 0.985, 0.94, 0.99};
    constexpr std::array<double, 4> offsets{0.05, -0.03, 0.12, -0.08};
    try {
        Rig rig("calibrated_chord.json", 16);
        engine::Engine& engine = rig.app.engine();
        engine::PitchGateDevice device;
        device.voices.clear();
        std::vector<engine::CvOutput> outputs;
        for (std::uint32_t v = 0; v < gains.size(); ++v) {
            const std::string number = std::to_string(v + 1);
            device.voices.push_back({.pitch = "Pitch " + number, .gate = "Gate " + number});
            outputs.emplace_back("Pitch " + number, 2 + v);
            outputs.emplace_back("Gate " + number, 6 + v);
        }
        set_cv_outputs(engine, outputs);
        // Each oscillator comes back on an input of its own.
        for (std::uint32_t v = 0; v < gains.size(); ++v) {
            INFO("voice " << v + 1);
            using Tuner = evenflow::app::VoiceTuner;
            Tuner tuner(engine, device,
                        {.voices = {v},
                         .input = v,
                         .lowest = 36,
                         .highest = 84,
                         .round_trip_frames = 4'096});
            const auto until = std::chrono::steady_clock::now() + seconds(60);
            while (tuner.step() != Tuner::Step::done && tuner.step() != Tuner::Step::trouble
                   && tuner.step() != Tuner::Step::stopped
                   && std::chrono::steady_clock::now() < until) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                (void)tuner.poll();
                if (tuner.step() == Tuner::Step::by_hand && tuner.heard()) {
                    tuner.go_on();
                }
            }
            INFO("trouble " << static_cast<int>(tuner.trouble()) << " at note " << tuner.note());
            REQUIRE(tuner.step() == Tuner::Step::done);
            const Tuner::Voice& voice = tuner.voices().at(0);
            CHECK(voice.was_cents() > 30.0);
            CHECK(voice.left_cents < 2.0);
            const engine::PitchTable table = voice.table();
            CHECK(table.points.size() == 17);
            for (int note = 36; note <= 84; ++note) {
                INFO("note " << note);
                const double asked = (note - 60) / 12.0;
                const double played = offsets[v] + gains[v] * (asked + table.added_at(asked));
                CHECK(std::fabs(1'200.0 * (played - asked)) < 2.0);
            }
        }
        CHECK(rig.rack.stop());
    } catch (const Unavailable& reason) {
        SKIP(reason.what());
    }
}

// The patch, tests/vcv/clocked_sequencer.json, is a sequencer of eight steps, Rack's
// own SEQ3, with its clock and reset inputs on two of the app's outputs. Its
// steps send 0 to 7 V back, so each step can be told by its voltage.
TEST_CASE("Clock and reset drive Rack's sequencer for ten minutes without losing a step",
          "[vcv][sequencer][TEST-3][CV-30][CV-31][CV-32][CV-33][acceptance][scenario-6]")
{
    // Acceptance scenario 6.
    constexpr std::uint32_t clock_out = 2;
    constexpr std::uint32_t reset_out = 3;
    constexpr std::uint32_t steps_in = 2;
    constexpr std::size_t sequence = 8;
    // Four pulses a beat at 120 BPM.
    constexpr std::size_t pulse_frames = beat_frames / 4;
    constexpr std::size_t pulses = 600 * second_frames / pulse_frames;
    static_assert(pulses == 4'800);

    try {
        // Ten minutes of music, as fast as the two can play it.
        Rig rig("clocked_sequencer.json", 8,
                {.inputs = {steps_in}, .outputs = {clock_out, reset_out}}, Pace::unbounded);
        REQUIRE(rig.app.sample_rate() == static_cast<double>(second_frames));
        engine::Engine& engine = rig.app.engine();
        const TempFolder folder("project");
        engine::Project project(folder.path(), 1);
        const engine::TrackId track = project.add_audio_track("Clock");
        (void)project.add_device(track,
                                 engine::ClockDevice{.output = "Clock", .reset_output = "Reset"});
        set_cv_outputs(engine, {{"Clock", clock_out}, {"Reset", reset_out}});
        engine.update(project);

        // Leave the sequencer in the middle, so that the reset has work to do.
        double left_at = 0.0;
        for (int attempt = 0; attempt < 50 && left_at < 0.5; ++attempt) {
            REQUIRE(engine.transport().play());
            REQUIRE(rig.app.wait_frames(5 * pulse_frames / 2, seconds(60)));
            REQUIRE(engine.transport().stop());
            REQUIRE(engine.transport().stop()); // back to the start
            REQUIRE(rig.app.wait_frames(second_frames / 2, seconds(10)));
            left_at = rig.app.read_volts(steps_in);
        }
        REQUIRE(left_at > 0.5);
        REQUIRE(rig.app.wait_frames(second_frames, seconds(10)));
        CHECK(rig.app.read_volts(steps_in) == left_at); // it waits there (CV-33)
        const std::uint64_t ready = rig.app.frames();

        REQUIRE(engine.transport().play());
        const bool played = rig.app.wait_frames(601 * second_frames, seconds(200));
        INFO(rig.rack.log_tail());
        REQUIRE(played);

        // What was sent: a reset with the first pulse, and then the pulses, each
        // on its frame.
        const auto rises = [&](std::uint32_t channel) {
            std::vector<std::uint64_t> at;
            for (const AppSide::Change& change : rig.app.output_changes(channel)) {
                if (change.frame >= ready && change.volts > 2.5) {
                    at.push_back(change.frame);
                }
            }
            return at;
        };
        const auto resets = rises(reset_out);
        REQUIRE(resets.size() == 1);
        const std::uint64_t start = resets.front();
        const auto sent = rises(clock_out);
        REQUIRE(sent.size() > pulses);
        std::size_t misplaced = 0;
        for (std::size_t n = 0; n <= pulses; ++n) {
            misplaced += sent[n] == start + n * pulse_frames ? 0U : 1U;
        }
        CHECK(misplaced == 0);

        // What the sequencer did: step 1 on the reset, then one step for each
        // pulse, in order, always as long after it.
        std::vector<AppSide::Change> steps;
        for (const AppSide::Change& change : rig.app.input_changes(steps_in)) {
            if (change.frame >= ready) {
                steps.push_back(change);
            }
        }
        REQUIRE(steps.size() > pulses);
        const std::uint64_t delay = steps.front().frame - start;
        INFO("the first step came " << delay << " frames after its pulse");
        CHECK(delay < pulse_frames);
        std::size_t wrong = 0;
        std::size_t late = 0;
        for (std::size_t n = 0; n <= pulses; ++n) {
            const auto volts = static_cast<double>(n % sequence);
            wrong += std::fabs(steps[n].volts - volts) < 0.01 ? 0U : 1U;
            late += steps[n].frame == start + n * pulse_frames + delay ? 0U : 1U;
        }
        CHECK(wrong == 0);
        CHECK(late == 0);

        REQUIRE(engine.transport().stop());
        CHECK(rig.rack.stop());
    } catch (const Unavailable& reason) {
        SKIP(reason.what());
    }
}

// The patch, tests/vcv/four_loopbacks.json, sends four of the app's outputs straight back.
TEST_CASE("A patch of CV modules plays in Rack as it does in the loopback",
          "[vcv][modules][TEST-3][TOOL-8][TOOL-10][TOOL-12][TOOL-19][acceptance][scenario-61]")
{
    constexpr std::uint32_t first = 2;
    constexpr std::uint32_t signals = 4;
    constexpr std::size_t frames = evenflow::test::patch_notes * beat_frames;
    const std::vector<engine::CvOutput> outputs{{"Pitch", 2}, {"Held", 3}, {"A", 4}, {"B", 5}};
    const TempFolder folder("project");
    engine::Project project(folder.path(), 1);
    evenflow::test::patch_of_modules(project);
    std::array<std::vector<float>, signals> expected;
    {
        engine::Engine alone;
        set_cv_outputs(alone, outputs);
        evenflow::test::Tap tap{alone};
        engine::LoopbackDevice device{tap, {.sample_rate = static_cast<double>(second_frames),
                                            .max_block_frames = 64,
                                            .input_channels = 6,
                                            .output_channels = 6}};
        device.start();
        alone.update(project);
        REQUIRE(alone.transport().play());
        device.step(frames + 64);
        device.stop();
        for (std::uint32_t c = 0; c < signals; ++c) {
            for (std::size_t n = 0; n < frames; ++n) {
                expected[c].push_back(static_cast<float>(tap.output(first + c, n)));
            }
        }
    }
    try {
        Rig rig("four_loopbacks.json", 8);
        REQUIRE(rig.app.sample_rate() == static_cast<double>(second_frames));
        engine::Engine& engine = rig.app.engine();
        set_cv_outputs(engine, outputs);
        engine.update(project);
        rig.app.record(frames + 2 * second_frames);
        REQUIRE(engine.transport().play());
        REQUIRE(rig.app.wait_recorded(seconds(30)));
        INFO(rig.rack.log_tail());

        // How much later it all comes: where the first envelope starts, which one it is.
        const std::uint32_t started = first_above(expected[2], 0.05, 0).value_or(frames)
                                              < first_above(expected[3], 0.05, 0).value_or(frames)
                                          ? 2
                                          : 3;
        const auto sent = first_above(expected[started], 0.05);
        const auto came = first_above(rig.app.recorded(first + started), 0.05);
        REQUIRE(sent.has_value());
        REQUIRE(came.has_value());
        REQUIRE(*came >= *sent);
        const std::size_t later = *came - *sent;
        INFO("it came back " << later << " frames later");
        REQUIRE(later < second_frames);
        // The LFO goes on from where it is when the song starts, so it is on its sample too.
        for (std::uint32_t c = 0; c < signals; ++c) {
            INFO("output " << outputs[c].name);
            const std::vector<float>& heard = rig.app.recorded(first + c);
            REQUIRE(heard.size() >= frames + later);
            float farthest = 0.0f;
            for (std::size_t n = 0; n < frames; ++n) {
                farthest = std::max(farthest, std::fabs(heard[n + later] - expected[c][n]));
            }
            CHECK(static_cast<double>(farthest) * engine::default_cv_span_volts < 0.002);
        }
        CHECK(rig.rack.stop());
    } catch (const Unavailable& reason) {
        SKIP(reason.what());
    }
}
