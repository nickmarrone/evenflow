// SPDX-License-Identifier: AGPL-3.0-or-later

// Modulators with a copy for each voice, the values every note has, and what a Destination
// with one value for all notes gets from them (VOX-1, VOX-2, VOX-4, VOX-7, VOX-8).
//
// At 120 BPM and 48 kHz a frame is 3.36 ticks, so a multiple of 25 frames is a whole number
// of ticks: the notes that go through the engine start and end on such frames.

#include "device_helpers.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/note_voices.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::mappings_of;
using evenflow::test::set_cv_outputs;

namespace {

constexpr double frame_seconds = 1.0 / 48000.0;
constexpr ModulationTime playing{.seconds_per_frame = frame_seconds};
constexpr std::size_t block = 480; // 10 ms
constexpr std::size_t fade = 240;  // 5 ms
constexpr ModulatorId envelope{1};
const ModulationDestination volume = TrackVolumeDestination{TrackId{1}};

// Rises in 100 ms and falls in 100 ms, in straight lines.
const Envelope lines{.attack_s = 0.1,
                     .decay_s = 0.0,
                     .release_s = 0.1,
                     .sustain = 1.0,
                     .attack_curve = 0.0,
                     .decay_curve = 0.0,
                     .release_curve = 0.0};

const ModulationAmount offset{.source = envelope, .destination = volume, .strength = 0.5};
const ModulationAmount whole_range{.source = envelope,
                                   .destination = volume,
                                   .mode = ModulationMode::range,
                                   .minimum = -1.0,
                                   .maximum = 1.0};

// One per-voice Source, whose whole output is added to a Destination at -1 on a range
// that is as wide, so that the Destination shows what one value for all notes gets.
struct Rig {
    explicit Rig(const Modulator& modulator, const ModulationAmount& amount = offset)
    {
        source = values.add_modulator(modulator);
        // The gate of its note starts each (TOOL-47).
        const NoteValueSource gate{.track = TrackId{1}, .value = NoteValue::gate};
        values.set_voices(values.add_note_value(gate), voices);
        finish(modulator.id, amount,
               {{.id = AmountId{8},
                 .source = gate,
                 .destination =
                     ModulatorSettingDestination{modulator.id, *gate_setting(modulator.kind)},
                 .strength = 1.0}});
    }
    explicit Rig(NoteValue value)
    {
        const NoteValueSource of{.track = TrackId{1}, .value = value};
        source = values.add_note_value(of);
        finish(of, offset);
    }

    void finish(const ModulationSource& from, ModulationAmount amount,
                std::vector<ModulationAmount> amounts = {})
    {
        values.set_voices(source, voices);
        index = values.add(volume, {.min = -1.0, .max = 1.0, .smoothed = false});
        amount.id = AmountId{9};
        amount.source = from;
        amounts.push_back(amount);
        values.connect(amounts);
        values.reserve_block(block);
        values.set_base(index, 0.0);
    }

    // The next block, in which `notes` start and end them; in runs of `run` frames.
    template <typename Notes>
    void next(const Notes& notes, std::size_t run = block)
    {
        voices.end_block(block * frame_seconds, values.sounding(voices));
        voices.begin_block();
        notes(voices);
        std::array<std::vector<double>, NoteVoices::count> each;
        for (std::size_t first = 0; first < block; first += run) {
            values.run(run, playing, 0, first);
            for (std::size_t n = 0; n < run; ++n) {
                mono.push_back(values.at(index).at(n));
            }
            for (std::size_t v = 0; v < each.size(); ++v) {
                for (std::size_t n = 0; n < run; ++n) {
                    each[v].push_back(values.voice_output(source, v, n));
                }
            }
        }
        last = each;
    }
    void pass(std::size_t blocks = 1)
    {
        for (std::size_t n = 0; n < blocks; ++n) {
            next([](NoteVoices&) {});
        }
    }

    NoteVoices voices;
    DestinationValues values;
    DestinationValues::SourceIndex source = 0;
    DestinationValues::Index index = 0;
    std::vector<double> mono;
    std::array<std::vector<double>, NoteVoices::count> last;
};

Modulator per_voice(ModulatorKind kind)
{
    return {.id = envelope, .kind = std::move(kind), .per_voice = true};
}

} // namespace

TEST_CASE("Two notes at once have an envelope each, from its own start", "[engine][VOX-1][TOOL-6]")
{
    // The same however the block is cut up.
    for (const std::size_t run : {block, std::size_t{96}, std::size_t{32}}) {
        CAPTURE(run);
        Rig rig(per_voice(lines));
        rig.next([](NoteVoices& voices) { voices.note_on(0, 60, 127, 100); }, run);
        CHECK(rig.last[0][99] == 0.0);
        CHECK(rig.last[0][340] == Approx(0.05).margin(3e-4));
        rig.pass();
        rig.next([](NoteVoices& voices) { voices.note_on(0, 64, 127, 50); }, run);
        // The first goes on as it was; the second starts from nothing.
        CHECK(rig.last[0][290] == Approx((2 * 480 + 190) / 4800.0).margin(3e-4));
        CHECK(rig.last[1][49] == 0.0);
        CHECK(rig.last[1][290] == Approx(0.05).margin(3e-4));
        // One is let go, and the other is not.
        rig.pass(12);
        rig.next([](NoteVoices& voices) { voices.note_off(0, 60, 0); }, run);
        CHECK(rig.last[0][240] == Approx(0.95).margin(3e-4));
        CHECK(rig.last[1][479] == 1.0);
    }
}

TEST_CASE("A control held by hand is where the hand has it for every note",
          "[engine][VOX-6][MOD-24][MOD-25]")
{
    Rig rig(per_voice(lines), whole_range);
    rig.next([](NoteVoices& voices) { voices.note_on(0, 60, 127, 0); });
    rig.pass(4);
    rig.next([](NoteVoices& voices) { voices.note_on(0, 64, 127, 0); });
    const auto voice = [&rig](std::size_t number, std::size_t frame) {
        return rig.values.voice_at(rig.index, rig.voices.track(), number, frame);
    };
    CHECK(voice(0, 400) > voice(1, 400) + 0.5);

    rig.values.take_over(volume, 0.25);
    rig.pass(2);
    for (const std::size_t frame : {std::size_t{0}, std::size_t{200}, block - 1}) {
        CHECK(voice(0, frame) == Approx(0.25));
        CHECK(voice(1, frame) == Approx(0.25));
    }
    // Given back, each goes to its own in two blocks, the first of them half-way.
    rig.values.release(volume, 2 * block);
    rig.pass();
    CHECK(voice(0, block - 1) == Approx(0.5 * 0.25 + 0.5 * (2.0 * rig.last[0][block - 1] - 1.0)).margin(1e-3));
    CHECK(voice(1, block - 1) == Approx(0.5 * 0.25 + 0.5 * (2.0 * rig.last[1][block - 1] - 1.0)).margin(1e-3));
    rig.pass();
    CHECK(voice(1, block - 1) == Approx(2.0 * rig.last[1][block - 1] - 1.0).margin(1e-3));
}

TEST_CASE("An LFO per voice starts its cycle with each note", "[engine][VOX-1]")
{
    Rig rig(per_voice(Lfo{.rate_hz = 10.0}));
    rig.next([](NoteVoices& voices) { voices.note_on(0, 60, 127, 0); });
    rig.next([](NoteVoices& voices) { voices.note_on(0, 64, 127, 240); });
    const auto sine = [](std::size_t n) {
        return std::sin(2.0 * 3.14159265358979 * 10.0 * static_cast<double>(n) * frame_seconds);
    };
    CHECK(rig.last[0][400] == Approx(sine(880)).margin(1e-6));
    CHECK(rig.last[1][400] == Approx(sine(160)).margin(1e-6));
}

TEST_CASE("A random Modulator per voice has a sequence for each note", "[engine][VOX-1][RND-5]")
{
    Rig rig(per_voice(RandomModulator{.synced = false, .rate_hz = 20.0}));
    rig.next([](NoteVoices& voices) {
        voices.note_on(0, 60, 127, 0);
        voices.note_on(0, 64, 127, 0);
    });
    CHECK(rig.last[0][10] != rig.last[1][10]);
    CHECK(rig.last[0][10] != rig.last[0][400]);
    const double first_note = rig.last[0][10];
    // A later note in the same voice does not repeat the one before.
    rig.next([](NoteVoices& voices) {
        voices.note_off(0, 60, 0);
        voices.note_off(0, 64, 0);
    });
    rig.pass(200);
    rig.next([](NoteVoices& voices) { voices.note_on(0, 60, 127, 0); });
    CHECK(rig.last[0][10] != first_note);
}

TEST_CASE("What has one value follows the most recent note through its release, then the one held",
          "[engine][VOX-4][VOX-7][TOOL-6]")
{
    Rig rig(per_voice(lines));
    rig.next([](NoteVoices& voices) { voices.note_on(0, 60, 127, 0); });
    rig.pass(10);
    CHECK(rig.mono.back() == Approx(1.0));
    // Another note: over to its envelope, which starts from nothing, without a jump.
    rig.mono.clear();
    rig.next([](NoteVoices& voices) { voices.note_on(0, 64, 127, 100); });
    CHECK(rig.mono[99] == Approx(1.0));
    // Half way on the line from the one to where the other is by then, at 0.05.
    CHECK(rig.mono[100 + fade / 2] == Approx(0.525).margin(0.01));
    CHECK(rig.mono[100 + fade] == Approx(rig.last[1][100 + fade]).margin(1e-9));
    rig.pass(12);

    // It is let go: through its release, though the first is still held.
    rig.mono.clear();
    rig.next([](NoteVoices& voices) { voices.note_off(0, 64, 0); });
    rig.pass(8);
    CHECK(rig.mono[2400] == Approx(0.5).margin(1e-3));
    CHECK(rig.mono[4319] == Approx(0.1).margin(1e-3));
    rig.pass(3);
    CHECK(rig.mono.back() == Approx(1.0));
    CHECK_FALSE(rig.voices.voice(1).in_use);
    double largest = 0.0;
    for (std::size_t n = 1; n < rig.mono.size(); ++n) {
        largest = std::max(largest, std::abs(rig.mono[n] - rig.mono[n - 1]));
    }
    CHECK(largest < 1.5 / fade);

    // With no note left it stays where it was.
    rig.next([](NoteVoices& voices) { voices.note_off(0, 60, 0); });
    rig.pass(12);
    CHECK(rig.mono.back() == Approx(0.0).margin(1e-9));
    CHECK_FALSE(rig.voices.voice(0).in_use);
}

TEST_CASE("Each note has its velocity, its pitch and a random value", "[engine][VOX-2]")
{
    Rig velocity(NoteValue::velocity);
    velocity.next([](NoteVoices& voices) {
        voices.note_on(0, 60, 1, 0);
        voices.note_on(0, 62, 64, 10);
        voices.note_on(0, 64, 127, 20);
    });
    CHECK(velocity.last[0][400] == 0.0);
    CHECK(velocity.last[1][400] == Approx(0.5));
    CHECK(velocity.last[2][400] == 1.0);
    velocity.next([](NoteVoices& voices) { voices.note_off(0, 64, 0); });
    velocity.pass();
    // Back to the most recent held, and there it stays.
    CHECK(velocity.mono.back() == Approx(0.5));
    velocity.next([](NoteVoices& voices) { voices.end_all(0); });
    velocity.pass(3);
    CHECK(velocity.mono.back() == Approx(0.5));
    // From nothing a note is there at once.
    velocity.mono.clear();
    velocity.next([](NoteVoices& voices) { voices.note_on(0, 60, 127, 30); });
    CHECK(velocity.mono[29] == Approx(0.5));
    CHECK(velocity.mono[30] == 1.0);

    Rig pitch(NoteValue::pitch);
    pitch.next([](NoteVoices& voices) {
        voices.note_on(0, 60, 1, 0);
        voices.note_on(0, 72, 1, 0);
        voices.note_on(0, 0, 1, 0);
        voices.note_on(0, 127, 1, 0);
    });
    CHECK(pitch.last[0][0] == 0.0);
    CHECK(pitch.last[1][0] == Approx(0.2));
    CHECK(pitch.last[2][0] == -1.0);
    CHECK(pitch.last[3][0] == Approx(67.0 / 60.0)); // an octave is always 1 V (TOOL-42)

    Rig random(NoteValue::random);
    random.next([](NoteVoices& voices) {
        voices.note_on(0, 60, 1, 0);
        voices.note_on(0, 72, 1, 0);
    });
    CHECK(random.last[0][0] == random.voices.voice(0).random);
    CHECK(random.last[0][0] != random.last[1][0]);
}

TEST_CASE("Every voice has its copy at 64 notes and beyond", "[engine][VOX-8][RT-1]")
{
    Rig rig(per_voice(lines));
    for (std::uint8_t round = 0; round < 4; ++round) {
        rig.next([&](NoteVoices& voices) {
            for (std::uint8_t pitch = 0; pitch < 100; ++pitch) {
                voices.note_on(round, pitch, 127, pitch);
            }
        });
    }
    std::array<double, NoteVoices::count> outputs{};
    CHECK(rig.values.voice_outputs_of(envelope, outputs) == NoteVoices::count);
    CAPTURE(outputs);
    CHECK(std::ranges::all_of(outputs, [](double value) { return value > 0.0 && value < 0.1; }));
    rig.next([](NoteVoices& voices) { voices.end_all(0); });
    rig.pass(12);
    CHECK(rig.values.voice_outputs_of(envelope, outputs) == 0);
}

TEST_CASE("The copies go on across an edit, and one that becomes per voice does not jump",
          "[engine][VOX-1][RT-2]")
{
    Rig before(per_voice(lines));
    before.next([](NoteVoices& voices) { voices.note_on(0, 60, 127, 0); });
    before.pass(4);
    Rig after(per_voice(lines));
    after.voices = before.voices;
    after.values.take_over_from(before.values);
    after.pass();
    CHECK(after.last[0][0] == Approx(before.last[0][479] + 1.0 / 4800.0).margin(1e-6));
    CHECK(after.mono[0] == Approx(after.last[0][0]).margin(1e-9));
}

namespace {

constexpr ModulatorId first_module{11};
constexpr ModulatorId second_module{12};

// Modules per voice with cables between them, from the notes of a track.
struct Patch {
    explicit Patch(const std::vector<std::pair<ModulatorId, ModulatorKind>>& modules)
    {
        for (const auto& [id, kind] : modules) {
            sources.push_back(
                values.add_modulator({.id = id, .kind = kind, .per_voice = true}));
            values.set_voices(sources.back(), voices);
        }
        for (const NoteValue value : {NoteValue::gate, NoteValue::pitch}) {
            values.set_voices(values.add_note_value({.track = TrackId{1}, .value = value}),
                              voices);
        }
    }
    void plug(const ModulationSource& from, ModulatorId to, std::size_t setting)
    {
        amounts.push_back({.id = AmountId{100 + amounts.size()},
                           .source = from,
                           .destination = ModulatorSettingDestination{to, setting},
                           .strength = 1.0});
    }
    void start()
    {
        values.connect(amounts);
        values.reserve_block(block);
    }
    template <typename Notes>
    void next(const Notes& notes)
    {
        voices.end_block(block * frame_seconds, values.sounding(voices));
        voices.begin_block();
        notes(voices);
        values.run(block, playing, 0, 0);
    }
    // In volts, of an output that goes from -5 V to +5 V.
    [[nodiscard]] double volts(std::size_t module, std::size_t voice, std::size_t frame) const
    {
        return 5.0 * values.voice_output(sources[module], voice, frame);
    }

    NoteVoices voices;
    DestinationValues values;
    std::vector<DestinationValues::SourceIndex> sources;
    std::vector<ModulationAmount> amounts;
};

const NoteValueSource note_gate{.track = TrackId{1}, .value = NoteValue::gate};
const NoteValueSource note_pitch{.track = TrackId{1}, .value = NoteValue::pitch};

} // namespace

TEST_CASE("A cable between two modules per voice carries each voice for itself",
          "[engine][TOOL-73][TOOL-74]")
{
    Attenuverter half;
    half.channels.at(0).level = 0.5;
    Patch rig({{first_module, Hold{}}, {second_module, half}});
    rig.plug(note_pitch, first_module, Hold::signal);
    rig.plug(note_gate, first_module, Hold::gates);
    rig.plug(ModuleOutput{first_module}, second_module, Attenuverter::channel);
    rig.start();
    rig.next([](NoteVoices& voices) {
        voices.note_on(0, 72, 100, 0);
        voices.note_on(0, 48, 100, 100);
        voices.note_on(0, 84, 100, 200);
    });
    CHECK(rig.volts(0, 0, 400) == Approx(1.0));
    CHECK(rig.volts(0, 1, 400) == Approx(-1.0));
    CHECK(rig.volts(0, 2, 400) == Approx(2.0));
    CHECK(rig.volts(1, 0, 400) == Approx(0.5));
    CHECK(rig.volts(1, 1, 400) == Approx(-0.5));
    CHECK(rig.volts(1, 2, 400) == Approx(1.0));
}

TEST_CASE("A copy begins as a new one with each note, whichever voice that takes",
          "[engine][TOOL-75][RT-1]")
{
    // It takes a second for a volt, but a new one begins where its input is.
    Slew slew;
    slew.rise_s = slew.fall_s = 10.0;
    // And the first gate that a new one gets is the one that it lets through.
    DivMult every_fourth;
    every_fourth.by = 4;
    Patch rig({{first_module, slew}, {second_module, every_fourth}});
    rig.plug(note_pitch, first_module, Slew::signal);
    rig.plug(note_gate, second_module, DivMult::gates);
    rig.start();
    std::size_t wrong = 0;
    std::bitset<NoteVoices::count> taken;
    // More than there are voices, so that notes also take those that still sound.
    for (std::size_t n = 0; n < 200; ++n) {
        const auto pitch = static_cast<std::uint8_t>(36 + n % 49);
        const auto frame = static_cast<std::uint32_t>(n % block);
        rig.next([&](NoteVoices& voices) {
            voices.note_on(static_cast<std::uint8_t>(n % 3), pitch, 100, frame);
        });
        std::size_t voice = 0;
        for (const NoteVoices::Event& event : rig.voices.events()) {
            voice = event.starts ? event.voice : voice;
        }
        taken.set(voice);
        const double wanted = (pitch - 60) / 12.0;
        wrong += std::abs(rig.volts(0, voice, frame) - wanted) > 1e-9 ? 1U : 0U;
        wrong += std::abs(rig.volts(0, voice, block - 1) - wanted) > 1e-9 ? 1U : 0U;
        wrong += rig.values.voice_output(rig.sources[1], voice, block - 1) > 0.5 ? 0U : 1U;
    }
    CHECK(wrong == 0);
    CHECK(taken.all());
}

// ---- Through the engine --------------------------------------------------------

namespace {

constexpr double span = 10.0;
constexpr std::size_t level_channel = 2;
const AudioFormat format{.sample_rate = 48000.0,
                         .max_block_frames = 64,
                         .input_channels = 3,
                         .output_channels = 3};

MidiNote note(std::uint8_t pitch, std::int64_t from_frame, std::int64_t to_frame,
              std::uint8_t velocity)
{
    const auto tick_at = [](std::int64_t frame) { return frame * 336 / 100; };
    return MidiNote{.pitch = pitch,
                    .start = tick_at(from_frame),
                    .length = tick_at(to_frame) - tick_at(from_frame),
                    .velocity = velocity};
}

// A MIDI Track with one clip, and an Audio Track with a CV level device at 0 V.
struct Played {
    Played()
        : keys(project.add_midi_track("Keys")), audio(project.add_audio_track("Audio")),
          level(project.add_device(audio, CvLevelDevice{.output = "Level"}))
    {
        project.set_launch_quantization(LaunchQuantization::none());
        set_cv_outputs(engine, {{"Level", level_channel, span}});
    }
    ~Played() { loopback.stop(); }

    void play(const std::vector<MidiNote>& notes, std::size_t frames)
    {
        const ClipId clip = project.create_midi_clip(keys, 0).id;
        for (const MidiNote& each : notes) {
            project.add_midi_note(project.clip_at(keys, 0), each);
        }
        engine.update(project);
        REQUIRE(engine.launch_clip(keys, clip));
        loopback.step(frames + 64);
    }
    // In parts of the CV level's whole way up.
    [[nodiscard]] double at(std::size_t frame) const
    {
        return static_cast<double>(tap.output(level_channel, frame));
    }

    evenflow::test::TempFolder folder;
    Project project{folder.path(), 1};
    TrackId keys;
    TrackId audio;
    DeviceId level;
    Engine engine;
    evenflow::test::Tap tap{engine};
    LoopbackDevice loopback{tap, format};
};

} // namespace

TEST_CASE("A clip's notes play per-voice Sources of their track", "[engine][VOX-2][VOX-4]")
{
    Played rig;
    rig.project.add_offset(NoteValueSource{.track = rig.keys, .value = NoteValue::velocity},
                           CvLevelDestination{rig.level}, 0.5);
    rig.play({note(60, 0, 9600, 127), note(64, 2400, 4800, 64)}, 9600);
    CHECK(rig.at(1200) == Approx(1.0).margin(1e-4));
    CHECK(rig.at(4000) == Approx(0.5).margin(1e-4));
    // Over by the block after its end, and 5 ms.
    CHECK(rig.at(5200) == Approx(1.0).margin(1e-4));
}

TEST_CASE("An envelope of a MIDI Track is per voice, and is heard through its release",
          "[engine][VOX-1][VOX-4][VOX-7]")
{
    Played rig;
    const ModulatorId added = rig.project.add_envelope(rig.keys);
    Modulator changed = rig.project.modulator(added);
    REQUIRE(changed.per_voice);
    changed.kind = lines;
    rig.project.set_modulator(changed);
    rig.project.add_offset(added, CvLevelDestination{rig.level}, 0.5);
    rig.play({note(60, 0, 24000, 127), note(64, 7200, 14400, 127)}, 24000);
    CHECK(rig.at(2400) == Approx(0.5).margin(1e-3));
    CHECK(rig.at(7100) == Approx(1.0).margin(1e-3));
    CHECK(rig.at(9600) == Approx(0.5).margin(1e-3));  // the second's attack
    CHECK(rig.at(16800) == Approx(0.5).margin(1e-3)); // its release
    CHECK(rig.at(20000) == Approx(1.0).margin(1e-3)); // the first, still held
}

// ---- In the document -----------------------------------------------------------

TEST_CASE("Per voice is only for what has notes, and never for a follower",
          "[engine][document][VOX-1]")
{
    evenflow::test::TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId keys = project.add_midi_track("Keys");
    const TrackId audio = project.add_audio_track("Audio");
    const auto switched_on = [&](ModulatorId id) {
        Modulator changed = project.modulator(id);
        changed.per_voice = true;
        project.set_modulator(changed);
        return id;
    };
    CHECK(project.per_voice(project.add_envelope(keys)));
    CHECK_FALSE(project.per_voice(project.add_lfo(keys)));
    CHECK(project.per_voice(switched_on(project.add_lfo(keys))));
    CHECK(project.per_voice(switched_on(project.add_step_sequencer(keys))));
    CHECK_FALSE(project.per_voice(switched_on(project.add_follower(keys))));
    CHECK_FALSE(project.modulator(project.add_envelope(audio)).per_voice);
    CHECK_FALSE(project.per_voice(switched_on(project.add_lfo(audio))));
    CHECK_FALSE(project.per_voice(switched_on(project.add_lfo())));

    // All the others too (TOOL-73), but for those of which there is only one.
    CHECK(project.per_voice(switched_on(project.add_module(Slew{}, keys))));
    CHECK(project.per_voice(switched_on(project.add_module(Vca{}, keys))));
    CHECK_FALSE(project.per_voice(switched_on(project.add_module(Keyframes{}, keys))));
    CHECK_FALSE(project.per_voice(switched_on(project.add_module(HardwareCvIn{}, keys))));
    CHECK_FALSE(project.per_voice(switched_on(project.add_module(Slew{}, audio))));

    CHECK(project.has(NoteValueSource{.track = keys}));
    CHECK_FALSE(project.has(NoteValueSource{.track = audio}));
}

TEST_CASE("A module is per voice only while all that it hears is", "[engine][document][TOOL-73]")
{
    evenflow::test::TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId keys = project.add_midi_track("Keys");
    const TrackId others = project.add_midi_track("Others");
    const ModulatorId lfo = project.add_lfo(keys);
    const ModulatorId slew = project.add_module(Slew{}, keys);
    const ModulatorId vca = project.add_module(Vca{}, keys);
    project.set_per_voice(slew, true);
    project.set_per_voice(vca, true);
    const auto into = [](ModulatorId module, std::size_t setting) {
        return ModulationDestination{ModulatorSettingDestination{module, setting}};
    };
    project.add_offset(slew, into(vca, Vca::Channel::signal), 1.0);
    CHECK(project.per_voice(vca));

    // One value for all comes in to the first, so neither has copies; until it has them too.
    project.add_offset(lfo, into(slew, Slew::signal), 1.0);
    CHECK_FALSE(project.per_voice(slew));
    CHECK_FALSE(project.per_voice(vca));
    CHECK(project.can_be_per_voice(vca));
    REQUIRE(project.per_voice_refusal(vca));
    CHECK(project.per_voice_refusal(vca)->starts_with("LFO 1 "));
    CHECK_THROWS(project.set_per_voice(vca, true));
    project.set_per_voice(lfo, true);
    CHECK(project.per_voice(slew));
    CHECK(project.per_voice(vca));

    // A loop of those that can be is no reason against it.
    project.add_offset(vca, into(slew, Slew::rise), 0.1);
    CHECK(project.per_voice(slew));

    const AmountId other =
        project.add_offset(NoteValueSource{.track = others, .value = NoteValue::gate},
                           into(vca, Vca::Channel::signal), 1.0);
    CHECK_FALSE(project.per_voice(vca));
    project.remove_amount(other);
    CHECK(project.per_voice(vca));

    // What comes as notes comes to the module, and not to a voice.
    const ModulatorId quantizer = project.add_module(Quantizer{}, keys);
    project.set_per_voice(quantizer, true);
    CHECK(project.per_voice(quantizer));
    (void)project.add_notes_cable(keys, quantizer);
    CHECK_FALSE(project.per_voice(quantizer));
}

TEST_CASE("A copy hears the notes of the track it is on", "[engine][document][VOX-2]")
{
    evenflow::test::TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId keys = project.add_midi_track("Keys");
    const TrackId other = project.add_midi_track("Other");
    const DeviceId device = project.add_device(keys, EffectDevice{});
    const EffectSettingDestination mix{.device = device, .setting = 0};
    REQUIRE(project.has(ModulationDestination{mix}));
    project.add_offset(NoteValueSource{.track = keys, .value = NoteValue::pitch}, mix, 0.5);

    const auto source_of_last = [&] {
        return std::get<NoteValueSource>(mappings_of(project).back().source);
    };
    project.paste_devices(project, {device}, other, std::nullopt, std::nullopt);
    REQUIRE(mappings_of(project).size() == 2);
    CHECK(source_of_last() == NoteValueSource{.track = other, .value = NoteValue::pitch});
    const TrackId twin = project.duplicate_track(keys);
    REQUIRE(mappings_of(project).size() == 3);
    CHECK(source_of_last().track == twin);
    // With its track goes what its notes move.
    project.remove_track(twin);
    CHECK(mappings_of(project).size() == 2);
}

TEST_CASE("Per voice and the Sources of notes are saved and opened again",
          "[engine][document][VOX-1][VOX-2]")
{
    evenflow::test::TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId keys = project.add_midi_track("Keys");
    (void)project.add_envelope(keys);
    (void)project.add_lfo(keys);
    for (const NoteValue value : {NoteValue::velocity, NoteValue::pitch, NoteValue::random}) {
        project.add_offset(NoteValueSource{.track = keys, .value = value},
                           TrackPanDestination{keys}, 0.25);
    }
    const std::string written = project_document(project);
    const Project opened = read_project_document(written, folder.path());
    CHECK(opened.amounts() == project.amounts());
    CHECK(opened.track(keys).modulators == project.track(keys).modulators);
    CHECK(project_document(opened) == written);
}
