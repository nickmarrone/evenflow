// SPDX-License-Identifier: AGPL-3.0-or-later

// What comes from the modular (CV-36 to CV-40): the module that hears an input of the device, by
// itself and in the engine.

#include "cv_patches.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/hardware_cv_in.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_hardware_inputs;
using evenflow::test::set_midi_outputs;

namespace {

// What the module makes of these volts at an input of a 10 V span.
struct Heard {
    std::vector<double> signal;
    std::vector<double> gate;
};
Heard hear(const std::vector<double>& volts, CvInput input = {.name = "In"},
           const HardwareCvIn& tool = {}, std::size_t block = 256)
{
    Built built;
    HardwareCvIn jack = tool;
    jack.input = input.name;
    built.add_tool(jack, 1, {input});
    CvFromDevice& module = *built.patch.modules.back().module->links().from_device;
    const auto graph = built.graph(256);
    std::vector<float> samples;
    for (const double each : volts) {
        samples.push_back(static_cast<float>(each / input.span_volts));
    }
    Heard heard{.signal = std::vector<double>(volts.size()),
                .gate = std::vector<double>(volts.size())};
    for (std::size_t at = 0; at < volts.size(); at += block) {
        const std::size_t frames = std::min(block, volts.size() - at);
        module.give(samples.data() + at, frames, graph->now());
        graph->run(frames, static_cast<std::int64_t>(at));
        graph->read(0, HardwareCvIn::signal, std::span{heard.signal}.subspan(at, frames));
        graph->read(0, HardwareCvIn::gate, std::span{heard.gate}.subspan(at, frames));
    }
    return heard;
}

// A voltage of a modular behind a capacitor, as the inputs of many interfaces have.
std::vector<double> through_a_capacitor(const std::vector<double>& volts)
{
    std::vector<double> out;
    const double keeps = std::exp(-1.0 / (0.06 * 48'000.0));
    double last = 0.0;
    double now = 0.0;
    for (const double each : volts) {
        now = keeps * (now + each - last);
        last = each;
        out.push_back(now);
    }
    return out;
}

std::vector<double> gates_at(const std::vector<std::pair<std::size_t, std::size_t>>& gates,
                             double high, std::size_t frames)
{
    std::vector<double> all(frames);
    for (const auto& [from, to] : gates) {
        std::fill(all.begin() + static_cast<std::ptrdiff_t>(from),
                  all.begin() + static_cast<std::ptrdiff_t>(to), high);
    }
    return all;
}

} // namespace

TEST_CASE("A Hardware CV in is CV sample by sample, in the volts that arrive",
          "[engine][cv][CV-36][CV-37]")
{
    std::vector<double> volts;
    for (std::size_t n = 0; n < 2000; ++n) {
        volts.push_back(4.0 * std::sin(0.37 * static_cast<double>(n)));
    }
    const std::size_t block = GENERATE(1U, 100U, 256U);
    const Heard heard = hear(volts, {.name = "In"}, {}, block);
    for (std::size_t n = 0; n < volts.size(); ++n) {
        REQUIRE_THAT(heard.signal[n], WithinAbs(volts[n], 1e-6));
    }

    // What is read is put right by the calibration (CV-3).
    const CvInput input{.name = "In", .span_volts = 5.0,
                        .calibration = {.offset_volts = 0.1, .gain = 0.98}};
    std::vector<double> read;
    for (const double each : volts) {
        read.push_back(0.1 + 0.98 * each);
    }
    const Heard put_right = hear(read, input);
    for (std::size_t n = 0; n < volts.size(); ++n) {
        REQUIRE_THAT(put_right.signal[n], WithinAbs(volts[n], 1e-6));
    }
}

TEST_CASE("A Hardware CV in is smoothed if it is asked to be", "[engine][cv][CV-37]")
{
    std::vector<double> volts(4800, 5.0);
    const Heard heard = hear(volts, {.name = "In"}, {.smooth_s = 0.05});
    CHECK(heard.signal[100] < 2.0);
    CHECK_THAT(heard.signal[2400], WithinAbs(4.95, 0.01));
    CHECK(std::ranges::is_sorted(heard.signal));
    // What is no number is silence.
    volts[100] = std::numeric_limits<double>::quiet_NaN();
    CHECK(hear(volts).signal[100] == 0.0);
    CHECK_THAT(hear(volts).signal[101], WithinAbs(5.0, 1e-6));
}

TEST_CASE("A gate from the modular goes by its level, or by its edges", "[engine][cv][CV-37][CV-40]")
{
    const std::vector<double> volts =
        gates_at({{100, 148}, {1000, 73'000}, {80'000, 80'500}, {80'600, 81'000}}, 5.0, 96'000);
    const auto check = [&volts](const Heard& heard) {
        for (std::size_t n = 0; n < volts.size(); ++n) {
            INFO(n);
            REQUIRE(heard.gate[n] == (volts[n] > 0.0 ? cv_gate_volts : 0.0));
        }
    };
    check(hear(volts));
    // Long after the voltage has leaked away the gate is still on.
    const std::vector<double> leaked = through_a_capacitor(volts);
    CHECK(leaked[70'000] < 0.01);
    check(hear(leaked, {.name = "In", .passes = CvInputPasses::changes_only}));

    // A slow curve is no gate there, however high.
    std::vector<double> slow;
    for (std::size_t n = 0; n < 48'000; ++n) {
        slow.push_back(5.0 * std::sin(0.0005 * static_cast<double>(n)));
    }
    const Heard none = hear(slow, {.name = "In", .passes = CvInputPasses::changes_only});
    CHECK(std::ranges::all_of(none.gate, [](double gate) { return gate == 0.0; }));
}

TEST_CASE("Through a loopback a voltage comes back within a thousandth of the span",
          "[engine][cv][CV-36][CV-37]")
{
    const TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Audio");
    const double sent = GENERATE(-4.2, 0.0, 1.0 / 12.0, 5.0);
    (void)project.add_device(track, CvLevelDevice{.output = "Out", .level_volts = sent});
    const ModulatorId in = project.add_module(HardwareCvIn{.input = "In"});
    // It moves another output, 1 V for 1 V: 5 V of a source are a whole, and so are the 20 V
    // that an output can be moved over.
    const CvLevelDestination arrives{project.add_device(track, CvLevelDevice{.output = "Back"})};
    (void)project.add_offset(ModuleOutput(in, HardwareCvIn::signal), arrives, 5.0 / 20.0);

    Engine engine;
    set_cv_outputs(engine, {{"Out", 2, 10.0}, {"Back", 3, 10.0}});
    set_hardware_inputs(engine, {}, {{.name = "In", .channel = 2}});
    LoopbackDevice device(engine, {.sample_rate = 48'000.0,
                                   .max_block_frames = 64,
                                   .input_channels = 4,
                                   .output_channels = 4});
    engine.update(project);
    device.step(4800);
    CHECK_THAT(engine.modulated(arrives).value(), WithinAbs(sent, 0.001 * 10.0));

    // With another span for what it reads the voltage is another.
    set_hardware_inputs(engine, {}, {{.name = "In", .channel = 2, .span_volts = 5.0}});
    device.step(4800);
    CHECK_THAT(engine.modulated(arrives).value(), WithinAbs(0.5 * sent, 0.001 * 10.0));

    // Missing, it is at 0 V, and is found again by its name (CV-39).
    set_hardware_inputs(engine, {}, {{.name = "Another", .channel = 2}});
    device.step(4800);
    CHECK(engine.modulated(arrives).value() == 0.0);
    set_hardware_inputs(engine, {}, {{.name = "Another", .channel = 2}, {"In", 1}});
    device.step(4800);
    CHECK(engine.modulated(arrives).value() == 0.0);
    set_hardware_inputs(engine, {}, {{.name = "In", .channel = 2}});
    device.step(4800);
    CHECK_THAT(engine.modulated(arrives).value(), WithinAbs(sent, 0.001 * 10.0));
    device.stop();
}

TEST_CASE("Pitch and gate of a modular play a track", "[engine][cv][CV-37][TOOL-51]")
{
    const TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_midi_track("Synth");
    project.set_track_midi_output(track, MidiOutputTarget{.port = "Out", .channel = 1});
    const auto patch = [&](const char* input, std::size_t output, NotesJack jack) {
        const ModulatorId in = project.add_module(HardwareCvIn{.input = input});
        (void)project.add_offset(ModuleOutput(in, output),
                                 NotesJackDestination{.to = track, .jack = jack}, 1.0);
    };
    patch("Pitch", HardwareCvIn::signal, NotesJack::pitch);
    patch("Gate", HardwareCvIn::gate, NotesJack::gate);

    // The engine's own outputs are the modular: two gates, with a pitch each.
    struct Modular final : AudioCallback {
        explicit Modular(Engine& to) : engine(to) {}
        void prepare(const AudioFormat& format) override { engine.prepare(format); }
        void process(const AudioBlock& block) noexcept override
        {
            engine.process(block);
            for (std::uint32_t n = 0; n < block.frames; ++n, ++frame) {
                block.outputs[2][n] = frame < 10'000 ? 0.05f : -0.1f; // 0.5 V and -1 V
                const bool on = (frame >= 5000 && frame < 7000)
                                || (frame >= 15'000 && frame < 16'000);
                block.outputs[3][n] = on ? 0.5f : 0.0f;
            }
        }
        void release() noexcept override { engine.release(); }
        Engine& engine;
        std::uint64_t frame = 0;
    };
    Engine engine;
    Modular modular(engine);
    set_midi_outputs(engine, {{"Out"}});
    set_hardware_inputs(engine, {}, {{.name = "Pitch", .channel = 2}, {.name = "Gate", .channel = 3}});
    LoopbackDevice device(modular, {.sample_rate = 48'000.0,
                                    .max_block_frames = 64,
                                    .input_channels = 4,
                                    .output_channels = 4,
                                    .midi_output_ports = 1});
    engine.update(project);
    device.step(20'000);
    std::vector<std::pair<std::uint64_t, int>> notes;
    for (const auto& event : device.midi_events(0)) {
        if (event.message.is_note_on()) {
            notes.emplace_back(event.frame, event.message.data1);
        }
    }
    CHECK(notes == std::vector<std::pair<std::uint64_t, int>>{{5064, 66}, {15'064, 48}});
    device.stop();
}

TEST_CASE("Hardware CV ins are checked, and what a Project keeps of one is its name",
          "[engine][CV-36][CV-39][PRJ-5]")
{
    Engine engine;
    const auto refused = [&engine](std::vector<HardwareInput> inputs, std::vector<CvInput> cv) {
        CHECK_THROWS_AS(set_hardware_inputs(engine, std::move(inputs), std::move(cv)),
                        std::invalid_argument);
        CHECK(engine.connections().cv_inputs.empty());
    };
    refused({}, {{.name = ""}});
    refused({}, {{.name = "A"}, {.name = "B"}}); // both on the first channel
    refused({}, {{.name = "A"}, {.name = "A", .channel = 1}});
    refused({}, {{.name = "A", .span_volts = 0.0}});
    refused({}, {{.name = "A", .calibration = {.gain = -1.0}}});
    refused({{.name = "Mic", .left = 1, .right = {}}}, {{.name = "A", .channel = 1}});

    const TempFolder folder;
    Project project(folder.path());
    const ModulatorId id = project.add_module(HardwareCvIn{.smooth_s = 0.5, .input = "From \"it\""});
    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.modulator(id) == project.modulator(id));
    CHECK(opened.modulator(id).range(HardwareCvIn::signal) == cv_bipolar);
}
