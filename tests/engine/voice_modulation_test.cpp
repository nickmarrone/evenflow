// SPDX-License-Identifier: AGPL-3.0-or-later

// The voices of the pitch and gate device as Modulation Sources, and their pitch
// as a Destination (CV-17), through the engine and the loopback device (TEST-2).
//
// At 120 BPM and 48 kHz a frame is 3.36 ticks, so a multiple of 25 frames is a
// whole number of ticks: the notes below start and end on such frames.

#include "device_helpers.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::Tap;
using evenflow::test::TempFolder;

namespace {

constexpr double sample_rate = 48000.0;
constexpr std::uint32_t block_frames = 64;
constexpr double span = 10.0;
// Main on outputs 0 and 1, then the CV outputs "Pitch 1", "Pitch 2", "Gate" and
// "Level".
constexpr std::size_t pitch_1 = 2;
constexpr std::size_t pitch_2 = 3;
constexpr std::size_t gate_1 = 4;
constexpr std::size_t level_channel = 5;
const AudioFormat format{.sample_rate = sample_rate,
                         .max_block_frames = block_frames,
                         .input_channels = 6,
                         .output_channels = 6};

// The tick that falls on `frame`, for a multiple of 25 frames.
constexpr Tick tick_at(std::int64_t frame)
{
    return frame * 336 / 100;
}

MidiNote note(std::uint8_t pitch, std::int64_t from_frame, std::int64_t to_frame,
              std::uint8_t velocity = 100)
{
    return MidiNote{.pitch = pitch,
                    .start = tick_at(from_frame),
                    .length = tick_at(to_frame) - tick_at(from_frame),
                    .velocity = velocity};
}

// The output of an LFO at frame `n` counted from when it started.
double sine(double rate_hz, std::size_t n)
{
    return std::sin(2.0 * std::numbers::pi * rate_hz * static_cast<double>(n) / sample_rate);
}

// A MIDI Track with an LFO and a pitch and gate device of two voices, whose
// pitches go to "Pitch 1" and "Pitch 2" and the first one's gate to "Gate", and an
// Audio Track with a CV level device at 0 V on "Level".
struct Rig {
    explicit Rig(double rate_hz = 5.0)
        : bass(project.add_midi_track("Bass")), audio(project.add_audio_track("Audio")),
          device(project.add_device(
              bass, PitchGateDevice{.voices = {{.pitch = "Pitch 1", .gate = "Gate"},
                                               {.pitch = "Pitch 2"}}})),
          level(project.add_device(audio, CvLevelDevice{.output = "Level"})),
          lfo(project.add_lfo(bass))
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_lfo_rate(lfo, rate_hz);
        engine.set_cv_outputs({{"Pitch 1", pitch_1, span},
                               {"Pitch 2", pitch_2, span},
                               {"Gate", gate_1, span},
                               {"Level", level_channel, span}});
    }
    ~Rig() { loopback.stop(); }

    [[nodiscard]] VoiceSource source(std::size_t voice, VoiceOutput output) const
    {
        return {.device = device, .voice = voice, .output = output};
    }
    // Maps what a voice puts out to the CV level, which then shows it at `volts`
    // for each 1.
    AmountId show(std::size_t voice, VoiceOutput output, double volts)
    {
        return project.add_offset(source(voice, output), CvLevelDestination{level},
                                  volts / (2.0 * span));
    }
    void play(const std::vector<MidiNote>& notes)
    {
        const ClipId clip = project.create_midi_clip(bass, 0).id;
        for (const MidiNote& each : notes) {
            project.add_midi_note(project.clip_at(bass, 0), each);
        }
        update();
        REQUIRE(engine.launch_clip(bass, clip));
    }
    void update() { engine.update(project); }
    // Runs until `frames` more frames of output have come back.
    void run(std::size_t frames)
    {
        loopback.step(frames + (ran == 0 ? block_frames : 0));
        ran += frames;
    }
    [[nodiscard]] double volts(std::size_t channel, std::size_t frame) const
    {
        return static_cast<double>(tap.output(channel, frame)) * span;
    }
    // The largest difference of the voltage from `expected(frame)` over the frames
    // [from, to).
    template <class Expected>
    [[nodiscard]] double error(std::size_t channel, std::size_t from, std::size_t to,
                               Expected&& expected) const
    {
        double largest = 0.0;
        for (std::size_t n = from; n < to; ++n) {
            largest = std::max(largest, std::abs(volts(channel, n) - expected(n)));
        }
        return largest;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId bass;
    TrackId audio;
    DeviceId device;
    DeviceId level;
    ModulatorId lfo;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice loopback{tap, format};
    std::size_t ran = 0;
};

// As near as a sample can say a voltage of this span.
constexpr double near = 2e-6;

double nothing(std::size_t)
{
    return 0.0;
}

} // namespace

TEST_CASE("An LFO adds vibrato to one voice's pitch only", "[engine][CV-17][CV-5][MOD-13]")
{
    // The acceptance of CV-17: two notes at once, one a voice, and a semitone of
    // vibrato on the first.
    Rig rig(6.0);
    (void)rig.project.add_offset(rig.lfo, VoicePitchDestination{rig.device, 0}, 1.0 / 24.0);
    rig.play({note(72, 0, 9000), note(48, 25, 9000)});
    CHECK_FALSE(rig.engine.modulated(VoicePitchDestination{rig.device, 0}));
    rig.run(10000);

    // Sample by sample, added to the note, and on after it.
    CHECK(rig.error(pitch_1, 0, 10000, [](std::size_t n) { return 1.0 + sine(6.0, n) / 12.0; })
          < near);
    CHECK(rig.error(pitch_2, 0, 10000, [](std::size_t n) { return n < 25 ? 0.0 : -1.0; }) < near);

    // What the app shows (MOD-6), in semitones.
    const std::optional<double> shown = rig.engine.modulated(VoicePitchDestination{rig.device, 0});
    REQUIRE(shown);
    CHECK(std::abs(*shown) <= 1.0);
    CHECK_FALSE(rig.engine.modulated(VoicePitchDestination{rig.device, 1}));
    CHECK_FALSE(rig.engine.modulated(VoicePitchDestination{rig.level, 0}));
}

TEST_CASE("Modulation adds an octave to a voice's pitch at most, either way",
          "[engine][CV-17][CV-4][MOD-1][MOD-3]")
{
    Rig rig(10.0);
    const AmountId amount =
        rig.project.add_offset(rig.lfo, VoicePitchDestination{rig.device, 0}, 1.0);
    rig.play({note(84, 0, 20000)});
    rig.run(4800);
    CHECK(rig.error(pitch_1, 0, 4800,
                    [](std::size_t n) {
                        return 2.0 + std::clamp(2.0 * sine(10.0, n), -1.0, 1.0);
                    })
          < 2e-4); // it goes straight between points (TOOL-38)
    // That is a limit of the modulation, not of the output.
    CHECK_FALSE(rig.engine.cv_clipping(static_cast<std::int32_t>(pitch_1)));

    // A Range mapping sets what is added, between its two ends.
    rig.project.set_amount_range(amount, -2.0, 7.0);
    rig.update();
    rig.run(4800);
    CHECK(rig.error(pitch_1, 4800 + 1000, 9600,
                    [](std::size_t n) {
                        return 2.0 + (-2.0 + 9.0 * 0.5 * (1.0 + sine(10.0, n))) / 12.0;
                    })
          < 2e-4);
}

TEST_CASE("A voice's gate is a Source, on the frames its output changes",
          "[engine][CV-17][CV-13][MOD-16]")
{
    Rig rig;
    const AmountId amount = rig.show(0, VoiceOutput::gate, 5.0);
    rig.project.change_device<PitchGateDevice>(rig.bass, rig.device, [](PitchGateDevice& device) {
        device.voices.resize(1);
        device.retrigger_ms = 1.0;
    });
    // One note goes straight into the next, with a retrigger gap between them.
    rig.play({note(60, 500, 1000), note(62, 1000, 2000)});
    SECTION("as it is") {}
    SECTION("with the switch, which does nothing to it")
    {
        rig.project.set_amount_unipolar(amount, true);
        rig.update();
    }
    rig.run(3000);
    const auto gate = [](std::size_t n) {
        return (n >= 500 && n < 1000) || (n >= 1048 && n < 2000) ? 5.0 : 0.0;
    };
    CHECK(rig.error(gate_1, 0, 3000, gate) == 0.0);
    CHECK(rig.error(level_channel, 0, 3000, gate) < near);
}

TEST_CASE("A voice's velocity is a Source from nothing to 1", "[engine][CV-17][CV-14]")
{
    Rig rig;
    rig.project.change_device<PitchGateDevice>(
        rig.bass, rig.device, [](PitchGateDevice& device) { device.voices.resize(1); });
    // It is one without a CV output of its own, and whatever the device's highest
    // voltage for it is.
    (void)rig.show(0, VoiceOutput::velocity, 8.0);
    rig.play({note(60, 0, 500, 1), note(60, 1000, 1500, 127), note(60, 2000, 2500, 64)});
    rig.run(3000);
    CHECK(rig.error(level_channel, 0, 3000,
                    [](std::size_t n) { return n < 1000 ? 0.0 : n < 2000 ? 8.0 : 4.0; })
          < near);
}

TEST_CASE("A voice's pitch is a Source over five octaves either way", "[engine][CV-17][CV-11]")
{
    Rig rig;
    rig.project.change_device<PitchGateDevice>(rig.bass, rig.device, [](PitchGateDevice& device) {
        device.voices.resize(1);
        device.transpose = 12;
    });
    (void)rig.show(0, VoiceOutput::pitch, 5.0); // so 1 V per octave again
    // Its own modulation is not part of it, or it could go round.
    (void)rig.project.add_offset(rig.lfo, VoicePitchDestination{rig.device, 0}, 0.5);
    rig.play({note(48, 500, 1000), note(72, 1000, 1500), note(6, 1500, 2000),
              note(127, 2000, 2500), note(0, 2500, 3000)});
    rig.run(3000);
    const auto expected = [](std::size_t n) {
        const double volts[]{1.0, 0.0, 2.0, -3.5, 5.0, -4.0};
        return volts[n / 500];
    };
    CHECK(rig.error(level_channel, 0, 3000, expected) < near);
    CHECK(rig.error(pitch_1, 0, 1500, expected) > 0.5);
}

TEST_CASE("A voice can move a volume and the strength of another mapping",
          "[engine][CV-17][MOD-7][MOD-11]")
{
    // The vibrato of the first voice comes in with its gate.
    Rig rig(6.0);
    const AmountId vibrato =
        rig.project.add_offset(rig.lfo, VoicePitchDestination{rig.device, 0}, 0.0);
    (void)rig.project.add_offset(rig.source(0, VoiceOutput::gate), AmountDestination{vibrato},
                                 1.0 / 48.0);
    (void)rig.project.add_offset(rig.source(0, VoiceOutput::gate),
                                 TrackVolumeDestination{rig.audio}, -0.5);
    rig.play({note(72, 1000, 3000)});
    rig.run(2500);
    CHECK(rig.engine.modulated(TrackVolumeDestination{rig.audio}).value_or(0.0) < -6.0);
    rig.run(2500);
    CHECK(rig.engine.modulated(TrackVolumeDestination{rig.audio}).value_or(-99.0) == Approx(0.0).margin(1e-9));
    CHECK(rig.error(pitch_1, 0, 5000,
                    [](std::size_t n) {
                        const double moved = n >= 1000 && n < 3000 ? sine(6.0, n) / 12.0 : 0.0;
                        return (n >= 1000 ? 1.0 : 0.0) + moved;
                    })
          < near);
}

TEST_CASE("An edit while a note plays moves nothing that a voice modulates",
          "[engine][CV-17][RT-2]")
{
    Rig rig(6.0);
    (void)rig.show(0, VoiceOutput::gate, 4.0);
    (void)rig.project.add_offset(rig.lfo, VoicePitchDestination{rig.device, 0}, 1.0 / 24.0);
    rig.play({note(72, 0, 9000)});
    rig.run(3000);
    rig.project.set_track_volume(rig.bass, -3.0);
    rig.update();
    rig.run(3000);
    CHECK(rig.error(level_channel, 0, 6000, [](std::size_t) { return 4.0; }) < near);
    CHECK(rig.error(pitch_1, 0, 6000, [](std::size_t n) { return 1.0 + sine(6.0, n) / 12.0; })
          < near);

    // Without the track, what its voice moved goes back over a few milliseconds,
    // never by more than a ramp's step a frame.
    rig.project.remove_track(rig.bass);
    rig.update();
    rig.run(3000);
    double step = 0.0;
    for (std::size_t n = 6000; n < 9000; ++n) {
        step = std::max(step, std::abs(rig.volts(level_channel, n) - rig.volts(level_channel, n - 1)));
    }
    CHECK(step < 0.1);
    CHECK(rig.error(level_channel, 8000, 9000, nothing) < near);
}

TEST_CASE("A voice's Source changes on the note's frame, whatever block that is in",
          "[engine][CV-17]")
{
    Rig rig;
    (void)rig.show(1, VoiceOutput::gate, 5.0);
    rig.play({note(60, 25, 2000), note(64, 50, 1025)});
    for (const std::size_t frames : std::initializer_list<std::size_t>{1, 7, 64, 65, 100, 763, 1000}) {
        rig.run(frames);
    }
    CHECK(rig.error(level_channel, 0, 2000,
                    [](std::size_t n) { return n >= 50 && n < 1025 ? 5.0 : 0.0; })
          < near);
}

namespace {

// Four voices on CV outputs of their own, played by a track whose LFO has a copy for each
// note.
struct FourVoices {
    static constexpr std::size_t first_channel = 2;

    FourVoices()
    {
        PitchGateDevice four;
        four.voices.clear();
        std::vector<CvOutput> outputs;
        for (std::size_t v = 0; v < 4; ++v) {
            const std::string name = "Pitch " + std::to_string(v + 1);
            four.voices.push_back({.pitch = name});
            outputs.push_back({name, static_cast<std::uint32_t>(first_channel + v), span});
        }
        device = project.add_device(keys, four);
        lfo = project.add_lfo(keys);
        project.set_lfo_rate(lfo, 5.0);
        Modulator changed = project.modulator(lfo);
        changed.per_voice = true;
        project.set_modulator(changed);
        project.set_launch_quantization(LaunchQuantization::none());
        engine.set_cv_outputs(outputs);
    }
    ~FourVoices() { loopback.stop(); }

    void map(const ModulationSource& source, double semitones)
    {
        for (std::size_t v = 0; v < 4; ++v) {
            (void)project.add_offset(source, VoicePitchDestination{device, v}, semitones / 24.0);
        }
    }
    void play(const std::vector<MidiNote>& notes, std::size_t frames)
    {
        const ClipId clip = project.create_midi_clip(keys, 0).id;
        for (const MidiNote& each : notes) {
            project.add_midi_note(project.clip_at(keys, 0), each);
        }
        engine.update(project);
        REQUIRE(engine.launch_clip(keys, clip));
        loopback.step(frames + block_frames);
    }
    [[nodiscard]] double volts(std::size_t voice, std::size_t frame) const
    {
        return static_cast<double>(tap.output(first_channel + voice, frame)) * span;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId keys = project.add_midi_track("Keys");
    DeviceId device{};
    ModulatorId lfo{};
    Engine engine;
    Tap tap{engine};
    LoopbackDevice loopback{tap, format};
};

} // namespace

TEST_CASE("Four voices each follow their own LFO",
          "[engine][VOX-1][VOX-3][CV-17][acceptance][scenario-17]")
{
    FourVoices rig;
    rig.map(rig.lfo, 12.0);
    const std::array<std::size_t, 4> starts{0, 1000, 2500, 4125};
    rig.play({note(60, 0, 19000), note(62, 1000, 19000), note(64, 2500, 19000),
              note(65, 4125, 19000)},
             19000);
    const std::array<double, 4> pitches{0.0, 2.0 / 12.0, 4.0 / 12.0, 5.0 / 12.0};
    for (std::size_t v = 0; v < 4; ++v) {
        CAPTURE(v);
        double largest = 0.0;
        // From the note's first sample on.
        for (std::size_t n = starts[v]; n < 19000; ++n) {
            largest = std::max(largest, std::abs(rig.volts(v, n) - pitches[v]
                                                 - sine(5.0, n - starts[v])));
        }
        CHECK(largest < 0.001 * span);
    }
}

TEST_CASE("A CV voice keeps its own modulation after its note, whoever has the voice next",
          "[engine][VOX-3][VOX-6][CV-17]")
{
    FourVoices rig;
    // By velocity, from nothing to a semitone; and a wide one for all of them.
    rig.map(NoteValueSource{.track = rig.keys, .value = NoteValue::velocity}, 1.0);
    const ModulatorId wide = rig.project.add_lfo(rig.keys);
    rig.project.set_lfo_rate(wide, 5.0);
    rig.map(wide, 6.0);
    // The second starts long after the first has ended, on the next CV voice.
    rig.play({note(60, 0, 2400, 127), note(60, 9600, 12000, 1)}, 14400);
    const auto largest = [&rig](std::size_t voice, std::size_t from, std::size_t to, double own) {
        double error = 0.0;
        for (std::size_t n = from; n < to; ++n) {
            error = std::max(error, std::abs(rig.volts(voice, n)
                                             - (6.0 * sine(5.0, n) + own) / 12.0));
        }
        return error;
    };
    CHECK(largest(0, 0, 14400, 1.0) < 0.001 * span);
    CHECK(largest(1, 9600, 14400, 0.0) < 0.001 * span);
}
