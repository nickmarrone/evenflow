// SPDX-License-Identifier: AGPL-3.0-or-later

// An output of the patch that goes straight to a Hardware CV out (TOOL-34): volt for volt.

#include "output_tap.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/hardware_cv_out.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using Catch::Matchers::WithinAbs;
using evenflow::test::set_cv_outputs;

namespace {

constexpr double rate = 48'000.0;
constexpr std::uint32_t block = 64;
constexpr Tick beat = ticks_per_quarter_note;

struct Rig {
    explicit Rig(double span = 10.0)
    {
        set_cv_outputs(engine, {{"Pitch", 2, span}, {"Other", 3, span}});
        out = project.add_module(HardwareCvOut{.output = "Pitch"});
        span_volts = span;
        device.start();
    }
    ~Rig() { device.stop(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;
    Rig(Rig&&) = delete;
    Rig& operator=(Rig&&) = delete;

    void patch(const ModulationSource& from, double strength = 1.0)
    {
        (void)project.add_offset(from, ModulatorSettingDestination{out, HardwareCvOut::signal},
                                 strength);
    }
    std::vector<double> run(std::size_t frames, std::size_t channel = 2)
    {
        const std::size_t before = heard;
        device.step(frames + (heard == 0 ? block : 0)); // the loopback gives it a block later
        heard += frames;
        std::vector<double> volts;
        for (std::size_t n = before; n < heard; ++n) {
            volts.push_back(static_cast<double>(tap.output(channel, n)) * span_volts);
        }
        return volts;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    ModulatorId out{};
    double span_volts = 10.0;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device{tap, {.sample_rate = rate,
                                .max_block_frames = block,
                                .input_channels = 4,
                                .output_channels = 4}};
    std::size_t heard = 0;
};

} // namespace

TEST_CASE("What is patched to a Hardware CV out leaves volt for volt", "[engine][cv][TOOL-34]")
{
    Rig rig;
    const ModulatorId lfo = rig.project.add_lfo();
    rig.project.set_lfo_rate(lfo, 3.0);
    rig.patch(lfo);
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.transport().play());
    const std::vector<double> volts = rig.run(24'000);
    for (std::size_t n = 0; n < volts.size(); ++n) {
        const double wave =
            5.0 * std::sin(2.0 * std::numbers::pi * 3.0 * static_cast<double>(n) / rate);
        REQUIRE_THAT(volts[n], WithinAbs(wave, 0.003));
    }
}

TEST_CASE("A note's pitch and gate leave on its frame, a volt an octave", "[engine][cv][TOOL-34]")
{
    Rig rig;
    const TrackId keys = rig.project.add_midi_track("Keys");
    const ClipId clip = rig.project.create_midi_clip_at(keys, 0, 4 * beat);
    for (int n = 0; n < 4; ++n) {
        rig.project.add_midi_note(clip, {.pitch = static_cast<std::uint8_t>(60 + 7 * n),
                                         .start = n * beat,
                                         .length = beat / 2});
    }
    const ModulatorId gate = rig.project.add_module(HardwareCvOut{.output = "Other"}, keys);
    rig.patch(NoteValueSource{.track = keys, .value = NoteValue::pitch});
    (void)rig.project.add_offset(NoteValueSource{.track = keys, .value = NoteValue::gate},
                                 ModulatorSettingDestination{gate, HardwareCvOut::signal}, 1.0);
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.transport().play());
    rig.device.step(96'000 + block);
    constexpr std::size_t length = 24'000;
    for (std::size_t n = 0; n < 4; ++n) {
        CAPTURE(n);
        const double pitch = 7.0 * static_cast<double>(n) / 12.0;
        const std::size_t at = n * length;
        const auto volts = [&](std::size_t channel, std::size_t frame) {
            return static_cast<double>(rig.tap.output(channel, frame)) * 10.0;
        };
        CHECK_THAT(volts(2, at), WithinAbs(pitch, 1e-6));
        CHECK_THAT(volts(2, at + length - 1), WithinAbs(pitch, 1e-6));
        CHECK_THAT(volts(3, at), WithinAbs(cv_gate_volts, 1e-6));
        CHECK_THAT(volts(3, at + length / 2 - 1), WithinAbs(cv_gate_volts, 1e-6));
        CHECK_THAT(volts(3, at + length / 2), WithinAbs(0.0, 1e-6));
    }
}

TEST_CASE("It adds to what else goes there, stops where the output does, and is kept",
          "[engine][cv][TOOL-34][CV-4][CV-20]")
{
    Rig rig(5.0);
    const TrackId track = rig.project.add_audio_track("Levels");
    const DeviceId level =
        rig.project.add_device(track, CvLevelDevice{.output = "Pitch", .level_volts = 1.5});
    Modulator stands = rig.project.modulator(rig.out);
    std::get<HardwareCvOut>(stands.kind).volts = 2.0;
    rig.project.set_modulator(stands);
    rig.engine.update(rig.project);
    (void)rig.run(4'800);
    CHECK_THAT(rig.run(1)[0], WithinAbs(3.5, 1e-6));

    rig.project.set_device(track, level, &CvLevelDevice::level_volts, 4.5);
    rig.engine.update(rig.project);
    (void)rig.run(4'800);
    CHECK_THAT(rig.run(1)[0], WithinAbs(5.0, 1e-6));

    save_project(rig.project);
    const Project opened = open_project(rig.folder.path());
    CHECK(opened.modulators() == rig.project.modulators());

    // With no output of that name nothing leaves, and nothing else is moved.
    set_cv_outputs(rig.engine, {{"Pitch", 3, 5.0}, {"Another", 2, 5.0}});
    rig.engine.update(rig.project);
    (void)rig.run(4'800);
    CHECK(rig.run(1)[0] == 0.0);
}
