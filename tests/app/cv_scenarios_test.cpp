// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios of milestone 4 about patches of CV modules: 61 and 62. Scenario 63 is
// with the clock of the modular (engine/cv_clock_test.cpp).

#include "../engine/output_tap.hpp"
#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/attenuverter.hpp>
#include <evenflow/engine/bernoulli_gate.hpp>
#include <evenflow/engine/hold.hpp>
#include <evenflow/engine/keyframes.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/quantizer.hpp>
#include <evenflow/engine/rectifier.hpp>
#include <evenflow/engine/segments.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::Tap;
using evenflow::test::TempFolder;

namespace {

constexpr double rate = 48'000.0;
constexpr std::uint32_t block = 64;
constexpr double span = 10.0;
constexpr double volt_for_volt = 5.0 / 20.0; // of an output of a module to a CV level
constexpr Tick beat = ticks_per_quarter_note;
constexpr std::size_t beat_frames = 24'000;

// What the CV outputs carry from where the song starts, in volts.
std::array<std::vector<double>, 4> played(const Project& project, std::size_t frames)
{
    Engine engine;
    engine.set_cv_outputs({{"Pitch", 2, span}, {"Held", 3, span}, {"A", 4, span}, {"B", 5, span}});
    Tap tap{engine};
    LoopbackDevice device{tap, {.sample_rate = rate,
                                .max_block_frames = block,
                                .input_channels = 6,
                                .output_channels = 6}};
    device.start();
    engine.update(project);
    REQUIRE(engine.transport().play());
    device.step(frames + block);
    device.stop();
    std::array<std::vector<double>, 4> volts;
    for (std::size_t c = 0; c < volts.size(); ++c) {
        for (std::size_t n = 0; n < frames; ++n) {
            volts[c].push_back(static_cast<double>(tap.output(c + 2, n)) * span);
        }
    }
    return volts;
}

} // namespace

TEST_CASE("Acceptance scenario 61: a patch of modules is on its samples, and the same once reopened",
          "[app][engine][cv][TOOL-8][TOOL-10][TOOL-12][TOOL-19][acceptance][scenario-61]")
{
    const TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId keys = project.add_midi_track("Keys");
    const ClipId clip = project.create_midi_clip_at(keys, 0, 8 * beat);
    constexpr std::size_t notes = 8;
    for (std::size_t n = 0; n < notes; ++n) {
        project.add_midi_note(clip, {.pitch = static_cast<std::uint8_t>(60 + n),
                                     .start = static_cast<Tick>(n) * beat,
                                     .length = beat / 2});
    }
    const auto output = [&](const char* name) {
        return project.add_device(keys, CvLevelDevice{.output = name});
    };
    const auto patch = [&](const ModulationSource& from, ModulatorId to, std::size_t input) {
        (void)project.add_offset(from, ModulatorSettingDestination{to, input}, 1.0);
    };
    const auto send = [&](const ModulationSource& from, const char* name) {
        (void)project.add_offset(from, CvLevelDestination{output(name)}, volt_for_volt);
    };
    const NoteValueSource gate{.track = keys, .value = NoteValue::gate};

    const ModulatorId lfo = project.add_lfo();
    project.set_lfo_rate(lfo, 0.7);
    Attenuverter over;
    over.channels[0] = {.level = -1.0, .turns_over = true};
    const ModulatorId attenuverter = project.add_tool(over);
    const ModulatorId rectifier = project.add_tool(Rectifier{});
    const ModulatorId quantizer = project.add_tool(Quantizer{});
    patch(lfo, attenuverter, Attenuverter::channel);
    patch(ModuleOutput(attenuverter, Attenuverter::output(0)), rectifier, Rectifier::signal);
    patch(ModuleOutput(rectifier, Rectifier::positive), quantizer, Quantizer::signal);
    send(ModuleOutput(quantizer, Quantizer::pitch), "Pitch");

    const ModulatorId hold = project.add_tool(Hold{});
    patch(lfo, hold, Hold::signal);
    patch(gate, hold, Hold::gates);
    send(hold, "Held");

    const ModulatorId bernoulli = project.add_tool(BernoulliGate{});
    patch(gate, bernoulli, BernoulliGate::gates);
    for (const std::size_t side : {0U, 1U}) {
        const ModulatorId envelope = project.add_tool(Segments::usual());
        project.set_gate(envelope, ModuleOutput(bernoulli, side));
        send(ModuleOutput(envelope, Segments::curve), side == 0 ? "A" : "B");
    }

    const auto volts = played(project, notes * beat_frames);
    const auto wave = [](std::size_t n) {
        return 5.0 * std::sin(2.0 * std::numbers::pi * 0.7 * static_cast<double>(n) / rate);
    };
    double farthest = 0.0;
    double off_a_step = 0.0;
    for (std::size_t n = 0; n < volts[0].size(); ++n) {
        // Turned over, and what is above 0 V.
        farthest = std::max(farthest, std::abs(volts[0][n] - std::max(-wave(n), 0.0)));
        const double steps = volts[0][n] * 12.0;
        off_a_step = std::max(off_a_step, std::abs(steps - std::round(steps)));
    }
    CHECK(farthest < 0.55 / 12.0 + 0.002); // it stays at a step for 5 % longer (TOOL-12)
    CHECK(off_a_step < 0.001);

    int to_a = 0;
    int to_b = 0;
    for (std::size_t note = 0; note < notes; ++note) {
        CAPTURE(note);
        const std::size_t at = note * beat_frames;
        // From the frame of the note on, and not before.
        CHECK(std::abs(volts[1][at] - wave(at)) < 0.002);
        CHECK(std::abs(volts[1][at + beat_frames - 1] - wave(at)) < 0.002);
        const bool a = volts[2][at + 480] > volts[2][at] + 0.01;
        const bool b = volts[3][at + 480] > volts[3][at] + 0.01;
        CHECK(a != b);
        to_a += a ? 1 : 0;
        to_b += b ? 1 : 0;
    }
    CHECK(to_a + to_b == static_cast<int>(notes));
    CHECK(to_a > 0);
    CHECK(to_b > 0);

    save_project(project);
    CHECK(played(open_project(folder.path()), notes * beat_frames) == volts);
}

TEST_CASE("Acceptance scenario 62: sixteen volumes move over keyframes, driven by a curve that is "
          "added to while it plays",
          "[app][engine][cv][TOOL-21][TOOL-22][TOOL-26][TOOL-28][acceptance][scenario-62]")
{
    const TempFolder folder;
    Engine engine;
    ProjectSession session{engine, folder.path() / "song"};
    Project& project = session.project();
    std::vector<TrackId> tracks;
    ModulatorId curve{};
    TrackId keys{};
    (void)session.editor().edit("Patch", [&] {
        project.set_launch_quantization(LaunchQuantization::none());
        keys = project.add_midi_track("Keys");
        const ClipId held = project.create_midi_clip_at(keys, 0, 32 * beat);
        project.add_midi_note(held, {.pitch = 60, .start = 0, .length = 31 * beat});
        Keyframes frames;
        frames.channels.assign(Keyframes::max_channels, {});
        for (std::size_t at = 0; at < 5; ++at) {
            Keyframes::Keyframe each{.position = static_cast<double>(at) / 4.0};
            for (std::size_t n = 0; n < Keyframes::max_channels; ++n) {
                each.levels[n] = static_cast<double>((n + 3 * at) % 16) / 15.0;
            }
            frames.keyframes.push_back(each);
        }
        const ModulatorId keyframes = project.add_tool(frames);
        Segments shape;
        shape.segments.clear();
        for (int n = 0; n < 12; ++n) {
            shape.segments.push_back({.id = n + 1, .level = n % 2 == 0 ? 8.0 : 1.0, .time_s = 0.15});
        }
        shape.loop = true;
        shape.loop_first = 3;
        shape.loop_last = 9;
        curve = project.add_tool(shape);
        project.set_gate(curve, NoteValueSource{.track = keys, .value = NoteValue::gate});
        (void)project.add_offset(ModuleOutput(curve, Segments::curve),
                                 ModulatorSettingDestination{keyframes, Keyframes::place}, 0.5);
        for (std::size_t n = 0; n < Keyframes::max_channels; ++n) {
            tracks.push_back(project.add_audio_track("Fader " + std::to_string(n + 1)));
            project.set_track_volume(tracks.back(), -20.0);
            (void)project.add_offset(ModuleOutput(keyframes, n),
                                     TrackVolumeDestination{tracks.back()}, 0.2);
        }
    });
    LoopbackDevice device{engine, {.sample_rate = rate,
                                   .max_block_frames = block,
                                   .input_channels = 2,
                                   .output_channels = 2}};
    device.start();
    session.editor().poll();
    REQUIRE(engine.transport().play());
    device.step(4'800);

    std::vector<double> before(tracks.size(), 0.0);
    std::vector<double> least(tracks.size(), 1.0e9);
    std::vector<double> most(tracks.size(), -1.0e9);
    const auto now = [&](std::size_t n) {
        const auto value = engine.modulated(TrackVolumeDestination{tracks[n]});
        REQUIRE(value);
        return *value;
    };
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        before[n] = now(n);
    }
    // A block at a time: none goes further in one than the steepest way there is.
    double furthest = 0.0;
    const auto run = [&](double seconds) {
        for (int blocks = static_cast<int>(seconds * rate / block); blocks > 0; --blocks) {
            session.editor().poll();
            device.step(block);
            for (std::size_t n = 0; n < tracks.size(); ++n) {
                const double value = now(n);
                furthest = std::max(furthest, std::abs(value - before[n]));
                least[n] = std::min(least[n], value);
                most[n] = std::max(most[n], value);
                before[n] = value;
            }
        }
    };
    run(2.5); // into the loop, and round it
    CHECK(engine.transport().state().playing);
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        CAPTURE(n);
        CHECK(most[n] - least[n] > 1.0); // dB
    }
    const double steepest = furthest;
    const std::string twelve = project_document(session.project());
    std::vector<std::string> steps;
    for (int added = 0; added < 3; ++added) {
        steps.push_back(project_document(session.project()));
        (void)session.editor().edit("Add Segment", [&] {
            Modulator changed = session.project().modulator(curve);
            auto& shape = std::get<Segments>(changed.kind);
            REQUIRE(shape.insert(5, {.id = 100 + added, .level = 4.0, .time_s = 0.15}));
            session.project().set_modulator(changed);
        });
        run(0.7);
    }
    CHECK(std::get<Segments>(session.project().modulator(curve).kind).segments.size() == 15);
    CHECK(furthest < 1.6 * steepest);
    while (!steps.empty()) {
        REQUIRE(session.undo());
        CHECK(project_document(session.project()) == steps.back());
        steps.pop_back();
        run(0.3);
    }
    CHECK(project_document(session.project()) == twelve);
    CHECK(furthest < 1.6 * steepest);
    device.stop();
}
