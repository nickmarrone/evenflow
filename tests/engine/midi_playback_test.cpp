// SPDX-License-Identifier: AGPL-3.0-or-later

// MIDI clips playing out a MIDI port: the engine's MIDI output, observed
// through the loopback device's MIDI ports (TEST-2), so no server is needed.
// Notes leave with the frame of their tick inside the block (SYNC-6, TR-6) and
// every note that starts also ends (MID-11), whatever stops the clip.

#include "midi_bytes.hpp"
#include "unity_level.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <stdexcept>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::MidiBuffer;
using evenflow::engine::MidiMessage;
using evenflow::engine::MidiNote;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::Project;
using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TrackId;
using evenflow::test::midi_file_bytes;
using evenflow::test::MidiTrackBytes;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_outputs;

namespace {

constexpr std::int64_t sample_rate = 48000;
constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter; // 4/4

// The first frame, counted from tick 0 with the transport running from there
// at a steady tempo, whose position is at or after tick t (TR-6), worked out
// from first principles: a frame is h * 80 640 / (6 000 * r) ticks at h
// hundredths of a BPM and rate r, so the answer is
// ceil(t * 6 000 * r / (h * 80 640)).
std::uint64_t frame_of(Tick t, std::int32_t hundredths_of_bpm = 12'000)
{
    const std::int64_t numerator = t * 6'000 * sample_rate;
    const std::int64_t denominator = std::int64_t{hundredths_of_bpm} * ticks_per_quarter_note;
    return static_cast<std::uint64_t>((numerator + denominator - 1) / denominator);
}

MidiNote note(std::uint8_t pitch, Tick start, Tick length, std::uint8_t velocity = 100)
{
    return MidiNote{.pitch = pitch, .start = start, .length = length, .velocity = velocity};
}

// What a port received, in a form that is easy to compare. Note off
// velocities are not compared.
struct Ev {
    std::uint64_t frame = 0;
    bool on = false;
    std::uint8_t channel = 0; // from 0, as on the wire
    std::uint8_t pitch = 0;
    std::uint8_t velocity = 0; // 0 for an off

    friend bool operator==(const Ev&, const Ev&) = default;
};

std::ostream& operator<<(std::ostream& out, const Ev& ev)
{
    return out << "{frame " << ev.frame << (ev.on ? " on " : " off ") << "ch" << int{ev.channel}
               << " pitch " << int{ev.pitch} << " vel " << int{ev.velocity} << "}";
}

Ev on(std::uint64_t frame, std::uint8_t channel, std::uint8_t pitch, std::uint8_t velocity = 100)
{
    return Ev{frame, true, channel, pitch, velocity};
}
Ev off(std::uint64_t frame, std::uint8_t channel, std::uint8_t pitch)
{
    return Ev{frame, false, channel, pitch, 0};
}

std::vector<Ev> received(const LoopbackDevice& device, std::uint32_t port)
{
    std::vector<Ev> events;
    for (const auto& event : device.midi_events(port)) {
        const MidiMessage& m = event.message;
        REQUIRE((m.is_note_on() || m.is_note_off()));
        // A note on with no velocity is a note off on the wire; never sent.
        REQUIRE(!(m.is_note_on() && m.data2 == 0));
        events.push_back(Ev{event.frame, m.is_note_on(), m.channel(), m.data1,
                            m.is_note_on() ? m.data2 : std::uint8_t{0}});
    }
    return events;
}

// A Project with a MIDI Track sending to port "Synth" on channel 3, no launch
// quantization, and an engine and a loopback device with two MIDI ports,
// "Synth" and "Drums".
struct Rig {
    explicit Rig(std::uint32_t block_frames = 64, Tempo tempo = Tempo{})
        : format{.sample_rate = static_cast<double>(sample_rate),
                 .max_block_frames = block_frames,
                 .input_channels = 0,
                 .output_channels = 2,
                 .midi_output_ports = 2},
          device(engine, format)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 3});
        set_midi_outputs(engine, {{"Synth"}, {"Drums"}});
        engine.transport().set_tempo(tempo);
    }
    ~Rig() { device.stop(); }

    // Hands the Project to the engine; the clips may be launched after this.
    void update() { engine.update(project); }
    void run(std::size_t frames) { device.step(frames); }
    [[nodiscard]] std::vector<Ev> synth() const { return received(device, 0); }
    [[nodiscard]] std::vector<Ev> drums() const { return received(device, 1); }

    // A clip in Scene `scene` with these notes; one bar long unless `length`.
    ClipId clip(std::size_t scene, const std::vector<MidiNote>& notes, Tick length = 0,
                TrackId on_track = TrackId{})
    {
        const TrackId target = on_track == TrackId{} ? track : on_track;
        const ClipId id = project.create_midi_clip(target, scene).id;
        if (length != 0) {
            project.set_midi_clip_length(project.clip_at(target, scene), length);
        }
        for (const MidiNote& n : notes) {
            project.add_midi_note(project.clip_at(target, scene), n);
        }
        return id;
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Hardware");
    Engine engine;
    AudioFormat format;
    LoopbackDevice device;
};

} // namespace

TEST_CASE("A MIDI buffer keeps its events in time order, and drops what does not fit",
          "[engine][SYNC-6]")
{
    MidiBuffer buffer(4);
    CHECK(buffer.push(10, MidiMessage::note_on(0, 60, 100)));
    CHECK(buffer.push(5, MidiMessage::note_on(1, 61, 90)));
    // The same frame stays in the order pushed: an off before an on.
    CHECK(buffer.push(10, MidiMessage::note_off(0, 60)));
    CHECK(buffer.push(10, MidiMessage::note_on(0, 60, 80)));
    REQUIRE(buffer.size() == 4);
    CHECK(buffer.events()[0].frame == 5);
    CHECK(buffer.events()[1].message == MidiMessage::note_on(0, 60, 100));
    CHECK(buffer.events()[2].message == MidiMessage::note_off(0, 60));
    CHECK(buffer.events()[3].message == MidiMessage::note_on(0, 60, 80));

    CHECK_FALSE(buffer.push(0, MidiMessage::note_on(0, 1, 1)));
    CHECK(buffer.dropped() == 1);
    CHECK(buffer.size() == 4);
    buffer.clear();
    CHECK(buffer.size() == 0);
    CHECK(buffer.dropped() == 0);

    CHECK(MidiMessage::note_on(15, 60, 100).status == 0x9F);
    CHECK(MidiMessage::note_off(2, 60).status == 0x82);
    CHECK(MidiMessage::note_off(2, 60).channel() == 2);
}

TEST_CASE("The loopback device records what each MIDI port is sent, with its device frame",
          "[engine][TEST-2]")
{
    // A callback that sends a note on every block, at frame 3 of port 1.
    class Sender final : public evenflow::engine::AudioCallback {
    public:
        void prepare(const AudioFormat&) override {}
        void process(const evenflow::engine::AudioBlock& block) noexcept override
        {
            for (float* output : block.outputs) {
                std::fill_n(output, block.frames, 0.0f);
            }
            for (MidiBuffer* buffer : block.midi_outputs) {
                buffer->clear();
            }
            REQUIRE(block.midi_outputs.size() == 2);
            block.midi_outputs[1]->push(3, MidiMessage::note_on(0, static_cast<std::uint8_t>(++count), 100));
        }
        void release() noexcept override {}
        int count = 0;
    } sender;
    const AudioFormat format{.sample_rate = 48000.0,
                             .max_block_frames = 32,
                             .input_channels = 0,
                             .output_channels = 2,
                             .midi_output_ports = 2};
    LoopbackDevice device(sender, format);

    device.step(96);

    CHECK(device.midi_events(0).empty());
    const auto events = device.midi_events(1);
    REQUIRE(events.size() == 3);
    CHECK(events[0].frame == 3);
    CHECK(events[1].frame == 32 + 3);
    CHECK(events[2].frame == 64 + 3);
    CHECK(events[2].message.data1 == 3);
    CHECK(device.midi_events(7).empty());
    device.clear_midi_events();
    CHECK(device.midi_events(1).empty());
}

TEST_CASE("Notes from an imported file arrive at a loopback MIDI port at the right times",
          "[engine][MID-2][MID-3][TRK-12][SYNC-6][TR-6]")
{
    // At 96 file ticks to the quarter note a triplet eighth is 32: three
    // triplet notes, then a quarter note on the next beat.
    MidiTrackBytes file_track;
    file_track.note_on(0, 0, 60, 100)
        .note_off(32, 0, 60)
        .note_on(0, 0, 62, 90)
        .note_off(32, 0, 62)
        .note_on(0, 0, 64, 80)
        .note_off(32, 0, 64)
        .note_on(0, 0, 67, 70)
        .note_off(96, 0, 67)
        .end();
    TempFolder sources;
    const auto file = sources.write("tune.mid", midi_file_bytes(0, 96, {file_track}));

    const std::int32_t hundredths = GENERATE(12'000, 13'337, 9'999);
    const std::uint32_t block_frames = GENERATE(64u, 480u, 37u);
    CAPTURE(hundredths, block_frames);
    Rig rig(block_frames, Tempo::from_hundredths_of_bpm(hundredths));
    const ClipId clip = rig.project.import_midi_file(rig.track, 0, file).at(0);
    rig.update();

    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(static_cast<std::size_t>(frame_of(bar, hundredths)) - 1);

    // Each tick sounds on the first frame at or after it; the output port's
    // channel 3 is 2 on the wire.
    const Tick third = quarter / 3;
    CHECK(rig.synth() == std::vector<Ev>{on(frame_of(0, hundredths), 2, 60, 100),
                                         off(frame_of(third, hundredths), 2, 60),
                                         on(frame_of(third, hundredths), 2, 62, 90),
                                         off(frame_of(2 * third, hundredths), 2, 62),
                                         on(frame_of(2 * third, hundredths), 2, 64, 80),
                                         off(frame_of(3 * third, hundredths), 2, 64),
                                         on(frame_of(quarter, hundredths), 2, 67, 70),
                                         off(frame_of(2 * quarter, hundredths), 2, 67)});
    CHECK(rig.drums().empty());
}

TEST_CASE("A MIDI clip loops, and a note still sounding at the loop point ends there",
          "[engine][MID-10][MID-11][SYNC-6]")
{
    Rig rig;
    // C and E stay on to the bar line; E also starts on it; the clip is a bar.
    const ClipId clip = rig.clip(0, {note(60, 0, quarter), note(64, 3 * quarter, 2 * quarter),
                                     note(67, 0, bar)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(static_cast<std::size_t>(frame_of(2 * bar)) + 100);

    // A note's off comes before the note on that starts on the same frame.
    std::vector<Ev> expected;
    for (Tick n = 0; n < 2; ++n) {
        const Tick at = n * bar;
        expected.push_back(on(frame_of(at), 2, 60));
        expected.push_back(on(frame_of(at), 2, 67));
        expected.push_back(off(frame_of(at + quarter), 2, 60));
        expected.push_back(on(frame_of(at + 3 * quarter), 2, 64));
        expected.push_back(off(frame_of(at + bar), 2, 64)); // cut off by the loop
        expected.push_back(off(frame_of(at + bar), 2, 67));
    }
    expected.push_back(on(frame_of(2 * bar), 2, 60));
    expected.push_back(on(frame_of(2 * bar), 2, 67));
    auto got = rig.synth();
    // The second pass's offs and the third pass's ons share a frame: offs first.
    for (std::size_t n = 0; n + 1 < got.size(); ++n) {
        if (got[n].frame == got[n + 1].frame) {
            CHECK((!got[n].on || got[n + 1].on));
        }
    }
    // Same events, same frames, whatever the order of notes within a frame.
    const auto key = [](const Ev& a, const Ev& b) {
        return a.frame != b.frame ? a.frame < b.frame
               : a.on != b.on    ? !a.on
                                 : a.pitch < b.pitch;
    };
    std::ranges::sort(got, key);
    std::ranges::sort(expected, key);
    CHECK(got == expected);
}

TEST_CASE("Without a loop a clip plays once, ends its notes at its end, and goes quiet",
          "[engine][MID-10][MID-11]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, quarter, 6 * quarter), note(62, 3 * quarter, quarter / 2)});
    rig.project.set_midi_clip_loop(rig.project.clip_at(rig.track, 0), false);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(static_cast<std::size_t>(frame_of(3 * bar)));

    CHECK(rig.synth() == std::vector<Ev>{on(frame_of(quarter), 2, 60),
                                         on(frame_of(3 * quarter), 2, 62),
                                         off(frame_of(3 * quarter + quarter / 2), 2, 62),
                                         off(frame_of(bar), 2, 60)});
    CHECK_FALSE(rig.engine.playback(rig.track).clip.has_value());
}

TEST_CASE("The start marker is where a clip begins, and its end and loop bound the notes",
          "[engine][MID-10]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, quarter), note(62, 2 * quarter, quarter),
                                     note(64, 3 * quarter, quarter)});
    // Plays from the second half of the bar to its third beat, looping there.
    rig.project.set_midi_clip_region(rig.project.clip_at(rig.track, 0), 2 * quarter, 3 * quarter);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(static_cast<std::size_t>(frame_of(3 * quarter)) + 10);

    // The note at the start marker plays at launch; the note after the end
    // marker never does; the clip loops back to the start marker each beat.
    CHECK(rig.synth() == std::vector<Ev>{on(frame_of(0), 2, 62),
                                         off(frame_of(quarter), 2, 62),
                                         on(frame_of(quarter), 2, 62),
                                         off(frame_of(2 * quarter), 2, 62),
                                         on(frame_of(2 * quarter), 2, 62),
                                         off(frame_of(3 * quarter), 2, 62),
                                         on(frame_of(3 * quarter), 2, 62)});
}

TEST_CASE("A loop inside a clip is entered from the lead-in before it", "[engine][MID-10]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, quarter / 2), note(62, 2 * quarter, quarter / 2),
                                     note(64, 3 * quarter, quarter / 2)});
    rig.project.set_midi_clip_loop(rig.project.clip_at(rig.track, 0),
        true, 2 * quarter, 2 * quarter);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(static_cast<std::size_t>(frame_of(bar + 2 * quarter)) + 10);

    // The lead-in plays once; then the loop's two beats repeat, and the
    // lead-in's note never sounds again.
    std::vector<Ev> expected{on(frame_of(0), 2, 60), off(frame_of(quarter / 2), 2, 60)};
    for (Tick n = 0; n < 2; ++n) {
        const Tick at = 2 * quarter + 2 * quarter * n;
        expected.push_back(on(frame_of(at), 2, 62));
        expected.push_back(off(frame_of(at + quarter / 2), 2, 62));
        expected.push_back(on(frame_of(at + quarter), 2, 64));
        expected.push_back(off(frame_of(at + quarter + quarter / 2), 2, 64));
    }
    expected.push_back(on(frame_of(6 * quarter), 2, 62));
    CHECK(rig.synth() == expected);
}

TEST_CASE("Stopping the transport ends every sounding note", "[engine][MID-11][TR-2]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, 3 * quarter), note(64, quarter, 3 * quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(10'000);
    REQUIRE(rig.synth().size() == 1); // C is on
    const std::uint64_t stopped_at = rig.device.frames_run();

    REQUIRE(rig.engine.transport().stop());
    rig.run(20'000);

    const auto events = rig.synth();
    REQUIRE(events.size() == 2);
    CHECK(events[0] == on(0, 2, 60));
    // The off follows at once: in the first block after the stop.
    CHECK(events[1].frame >= stopped_at);
    CHECK(events[1].frame < stopped_at + 64);
    CHECK_FALSE(events[1].on);
    CHECK(events[1].pitch == 60);
}

TEST_CASE("Releasing the engine ends every sounding note in the next block, once",
          "[engine][MID-11]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, 3 * quarter), note(64, quarter, 3 * quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(frame_of(2 * quarter));
    REQUIRE(rig.synth().size() == 2); // C and E are on
    const std::uint64_t released_at = rig.device.frames_run();

    rig.engine.release();
    rig.run(64 * 4);

    const auto events = rig.synth();
    REQUIRE(events.size() == 4);
    for (std::size_t n = 2; n < 4; ++n) {
        CHECK_FALSE(events[n].on);
        CHECK(events[n].channel == 2);
        CHECK(events[n].frame >= released_at);
        CHECK(events[n].frame < released_at + 64);
    }
    CHECK(((events[2].pitch == 60 && events[3].pitch == 64) ||
           (events[2].pitch == 64 && events[3].pitch == 60)));
    CHECK(rig.drums().empty());
}

TEST_CASE("A track's stop control ends its notes on the launch boundary", "[engine][MID-11][GRID-3]")
{
    Rig rig;
    rig.project.set_launch_quantization(LaunchQuantization{});
    const ClipId clip = rig.clip(0, {note(60, 0, 2 * bar)}, 2 * bar);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(1000);
    REQUIRE(rig.engine.stop_track(rig.track));
    rig.run(static_cast<std::size_t>(frame_of(2 * bar)));

    // Launched on the bar line (tick 0), stopped on the next one.
    CHECK(rig.synth() == std::vector<Ev>{on(frame_of(0), 2, 60), off(frame_of(bar), 2, 60)});
    CHECK_FALSE(rig.engine.playback(rig.track).clip.has_value());
}

TEST_CASE("A clip launched mid-bar waits for the bar line, and replaces the clip playing",
          "[engine][GRID-2][GRID-5][TR-12][MID-11]")
{
    Rig rig;
    rig.project.set_launch_quantization(LaunchQuantization{});
    // A has a note across the bar line; B plays a note straight away.
    const ClipId a = rig.clip(0, {note(60, quarter, 7 * quarter)}, 2 * bar);
    const ClipId b = rig.clip(1, {note(62, 0, quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, a));
    rig.run(40'000);
    CHECK(rig.engine.playback(rig.track).clip == a);

    REQUIRE(rig.engine.launch_clip(rig.track, b));
    rig.run(1000);
    // Pending until the boundary (GRID-5).
    CHECK(rig.engine.playback(rig.track).pending == b);
    CHECK(rig.engine.playback(rig.track).clip == a);
    rig.run(static_cast<std::size_t>(frame_of(bar + quarter)) + 10 - 41'000);

    // A's note ends, and B's note starts, on the bar line's frame: off first.
    CHECK(rig.synth() == std::vector<Ev>{on(frame_of(quarter), 2, 60),
                                         off(frame_of(bar), 2, 60),
                                         on(frame_of(bar), 2, 62),
                                         off(frame_of(bar + quarter), 2, 62)});
    CHECK(rig.engine.playback(rig.track).clip == b);
    CHECK_FALSE(rig.engine.playback(rig.track).pending.has_value());
}

TEST_CASE("An inactive clip does not play when launched", "[engine][AUD-46][MID-10]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, quarter)});
    rig.project.set_clip_active(rig.project.clip_at(rig.track, 0), false);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(20'000);
    CHECK(rig.synth().empty());
    CHECK_FALSE(rig.engine.playback(rig.track).clip.has_value());
}

TEST_CASE("A track sends to its own port and channel, or to none", "[engine][TRK-12][SYNC-6]")
{
    Rig rig;
    const TrackId drums = rig.project.add_midi_track("Drums");
    rig.project.set_track_midi_output(drums, MidiOutputTarget{.port = "Drums", .channel = 10});
    const TrackId lost = rig.project.add_midi_track("Elsewhere");
    rig.project.set_track_midi_output(lost, MidiOutputTarget{.port = "Not a port", .channel = 1});
    const TrackId silent = rig.project.add_midi_track("Nowhere");
    const ClipId a = rig.clip(0, {note(60, 0, quarter), note(61, quarter, quarter)});
    const ClipId b = rig.clip(0, {note(36, 0, quarter / 2)}, 0, drums);
    const ClipId c = rig.clip(0, {note(70, 0, quarter)}, 0, lost);
    const ClipId d = rig.clip(0, {note(71, 0, quarter)}, 0, silent);
    rig.update();
    REQUIRE(rig.engine.launch_scene(rig.project.scenes()[0].id));
    rig.run(static_cast<std::size_t>(frame_of(bar)));

    CHECK(rig.synth() == std::vector<Ev>{on(frame_of(0), 2, 60), off(frame_of(quarter), 2, 60),
                                         on(frame_of(quarter), 2, 61),
                                         off(frame_of(2 * quarter), 2, 61)});
    CHECK(rig.drums() == std::vector<Ev>{on(frame_of(0), 9, 36), off(frame_of(quarter / 2), 9, 36)});
    // The clips still play, to nowhere.
    CHECK(rig.engine.playback(lost).clip.has_value());
    CHECK(rig.engine.playback(silent).clip.has_value());
    (void)a;
    (void)b;
    (void)c;
    (void)d;
}

TEST_CASE("Tracks on one port are merged in time order", "[engine][TRK-12][SYNC-6]")
{
    Rig rig;
    const TrackId other = rig.project.add_midi_track("Second");
    rig.project.set_track_midi_output(other, MidiOutputTarget{.port = "Synth", .channel = 4});
    (void)rig.clip(0, {note(60, 2 * quarter, quarter)});
    (void)rig.clip(0, {note(62, quarter, quarter), note(64, 0, 10)}, 0, other);
    rig.update();
    REQUIRE(rig.engine.launch_scene(rig.project.scenes()[0].id));
    rig.run(static_cast<std::size_t>(frame_of(bar)));

    const auto events = rig.synth();
    CHECK(std::ranges::is_sorted(events, {}, &Ev::frame));
    CHECK(events.size() == 6);
    CHECK(events.front() == on(0, 3, 64));
    CHECK(std::ranges::count(events, on(frame_of(2 * quarter), 2, 60)) == 1);
    CHECK(std::ranges::count(events, on(frame_of(quarter), 3, 62)) == 1);
}

TEST_CASE("A Scene launch starts MIDI clips and audio clips on the same sample, and stops MIDI Tracks "
          "with an empty Slot",
          "[engine][GRID-10][GRID-11][MID-11]")
{
    Rig rig;
    rig.project.set_launch_quantization(LaunchQuantization{});
    const TrackId second = rig.project.add_midi_track("Second");
    rig.project.set_track_midi_output(second, MidiOutputTarget{.port = "Drums", .channel = 1});
    (void)rig.clip(0, {note(60, 0, 4 * bar)}, 4 * bar);
    (void)rig.clip(0, {note(61, 0, 4 * bar)}, 4 * bar, second);
    (void)rig.clip(1, {note(62, 0, quarter)});
    rig.update();

    REQUIRE(rig.engine.launch_scene(rig.project.scenes()[0].id));
    rig.run(10'000);
    // Scene 1 has a clip on the first track and nothing on the second: the
    // second track stops, and the first's note ends, on the next bar line.
    REQUIRE(rig.engine.launch_scene(rig.project.scenes()[1].id));
    rig.run(static_cast<std::size_t>(frame_of(bar)) + 100 - 10'000);

    CHECK(rig.synth() == std::vector<Ev>{on(frame_of(0), 2, 60), off(frame_of(bar), 2, 60),
                                         on(frame_of(bar), 2, 62)});
    CHECK(rig.drums() == std::vector<Ev>{on(frame_of(0), 0, 61), off(frame_of(bar), 0, 61)});
}

TEST_CASE("Edits reach a playing clip: new notes are heard, and removing the clip ends its notes",
          "[engine][RT-2][MID-11]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, 3 * quarter)}, 4 * bar);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(10'000);
    REQUIRE(rig.synth().size() == 1);

    // A note added ahead of the playhead is heard when the playhead gets there.
    rig.project.add_midi_note(rig.project.clip_at(rig.track, 0), note(65, quarter, quarter));
    rig.update();
    rig.run(40'000);
    CHECK(rig.synth() == std::vector<Ev>{on(frame_of(0), 2, 60), on(frame_of(quarter), 2, 65),
                                         off(frame_of(quarter + quarter), 2, 65)});

    // The clip is removed while C sounds: its note ends at once, no hanging note.
    const std::uint64_t removed_at = rig.device.frames_run();
    rig.project.remove_clip(rig.track, 0);
    rig.update();
    rig.run(2'000);
    const auto events = rig.synth();
    REQUIRE(events.size() == 4);
    CHECK_FALSE(events[3].on);
    CHECK(events[3].pitch == 60);
    CHECK(events[3].frame >= removed_at);
    CHECK(events[3].frame < removed_at + 128);
    rig.run(100'000);
    CHECK(rig.synth().size() == 4);
}

TEST_CASE("Changing a track's output moves its notes, and ends the ones sounding on the old one",
          "[engine][TRK-12][MID-11]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, bar), note(62, 2 * quarter, quarter)}, 2 * bar);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(10'000);
    REQUIRE(rig.synth().size() == 1);

    rig.project.set_track_midi_output(rig.track, MidiOutputTarget{.port = "Drums", .channel = 1});
    rig.update();
    rig.run(static_cast<std::size_t>(frame_of(bar)));

    // The note on the old port ends there; the next note goes to the new port.
    const auto synth = rig.synth();
    REQUIRE(synth.size() == 2);
    CHECK(synth[1] == off(synth[1].frame, 2, 60));
    CHECK(synth[1].frame >= 10'000);
    CHECK(synth[1].frame < 10'128);
    CHECK(rig.drums() == std::vector<Ev>{on(frame_of(2 * quarter), 0, 62),
                                         off(frame_of(3 * quarter), 0, 62)});
}

TEST_CASE("Naming the ports after the Project was handed over applies to it", "[engine][TRK-12]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, quarter)});
    set_midi_outputs(rig.engine, {});
    rig.update();
    set_midi_outputs(rig.engine, {{"Other"}, {"Synth"}});
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(static_cast<std::size_t>(frame_of(quarter)) + 10);

    // "Synth" is now the second port.
    CHECK(rig.synth().empty());
    CHECK(rig.drums() == std::vector<Ev>{on(frame_of(0), 2, 60), off(frame_of(quarter), 2, 60)});

    CHECK_THROWS_AS(set_midi_outputs(rig.engine, {{"A"}, {"A"}}), std::invalid_argument);
    CHECK_THROWS_AS(set_midi_outputs(rig.engine, {{""}}), std::invalid_argument);
}

TEST_CASE("A launch is quantized in ticks, so MIDI notes follow a change of tempo",
          "[engine][SYNC-6][TR-4]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, quarter), note(62, quarter, quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(frame_of(quarter));
    // Halve the tempo a quarter note in: the next quarter note takes twice as long.
    rig.engine.transport().set_tempo(Tempo::from_bpm(60.0));
    rig.run(3 * frame_of(quarter));

    const auto events = rig.synth();
    REQUIRE(events.size() == 4);
    CHECK(events[0] == on(0, 2, 60));
    CHECK(events[2] == on(frame_of(quarter), 2, 62));
    // The second quarter note lasts a second at 60 BPM, give or take the block
    // in which the tempo change took hold.
    CHECK(events[3].frame >= frame_of(quarter) + 48'000);
    CHECK(events[3].frame <= frame_of(quarter) + 48'000 + 64);
}

TEST_CASE("Rendering MIDI never allocates on the audio thread", "[engine][RT-1][SYNC-6]")
{
    // The rtsan preset runs every test with the realtime checks on: this one
    // has several tracks, loops, a launch and a Scene launch inside blocks.
    Rig rig(37);
    const TrackId second = rig.project.add_midi_track("Second");
    rig.project.set_track_midi_output(second, MidiOutputTarget{.port = "Drums", .channel = 2});
    const ClipId a = rig.clip(0, {note(60, 0, quarter), note(64, quarter, 2 * quarter)}, quarter * 2);
    (void)rig.clip(0, {note(36, 0, quarter / 4), note(38, quarter / 2, quarter / 4)}, quarter, second);
    const ClipId c = rig.clip(1, {note(61, 0, quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, a));
    rig.run(30'000);
    REQUIRE(rig.engine.launch_clip(rig.track, c));
    REQUIRE(rig.engine.launch_scene(rig.project.scenes()[0].id));
    rig.run(120'000);
    CHECK(rig.synth().size() > 8);
    CHECK(rig.drums().size() > 12);
}

// ---- Previewing a note (MID-28) ---------------------------------------------------------

namespace {

constexpr std::uint64_t preview_frames = 12'000; // Engine::preview_seconds at 48 kHz

} // namespace

TEST_CASE("A previewed note plays at once and ends after a short fixed time, with no clip playing",
          "[engine][MID-28][RT-1]")
{
    Rig rig;
    rig.update();
    REQUIRE(rig.engine.preview_note(rig.track, 64, 90));
    rig.run(64);
    // It starts on the first frame of the next block, on the track's port and channel.
    CHECK(rig.synth() == std::vector<Ev>{on(0, 2, 64, 90)});
    rig.run(preview_frames); // well past its end
    CHECK(rig.synth() == std::vector<Ev>{on(0, 2, 64, 90), off(preview_frames, 2, 64)});
    rig.run(preview_frames);
    CHECK(rig.synth().size() == 2); // and nothing else
    CHECK(rig.drums().empty());
}

TEST_CASE("The end of a previewed note falls on its frame whatever the block size",
          "[engine][MID-28]")
{
    const std::uint32_t block_frames = GENERATE(64u, 37u, 480u, 12'000u, 20'000u);
    CAPTURE(block_frames);
    Rig rig(block_frames);
    rig.update();
    REQUIRE(rig.engine.preview_note(rig.track, 60, 100));
    rig.run(3 * preview_frames);
    CHECK(rig.synth() == std::vector<Ev>{on(0, 2, 60, 100), off(preview_frames, 2, 60)});
}

TEST_CASE("Several previewed notes each end, and one asked for again is ended and restarted",
          "[engine][MID-28]")
{
    Rig rig;
    rig.update();
    REQUIRE(rig.engine.preview_note(rig.track, 60, 100));
    REQUIRE(rig.engine.preview_note(rig.track, 64, 80));
    rig.run(64 * 10);
    // Again, half way through its time.
    REQUIRE(rig.engine.preview_note(rig.track, 60, 70));
    rig.run(3 * preview_frames);
    std::size_t ons = 0;
    std::size_t offs = 0;
    for (const Ev& event : rig.synth()) {
        (event.on ? ons : offs) += 1;
    }
    CHECK(ons == 3);
    CHECK(offs == 3);
    const auto events = rig.synth();
    // The restart is an end and a start on the same frame, in that order.
    REQUIRE(events.size() == 6);
    CHECK(events[2] == off(640, 2, 60));
    CHECK(events[3] == on(640, 2, 60, 70));
    // The restarted note lasts a whole preview from its new start.
    CHECK(std::ranges::count(events, off(640 + preview_frames, 2, 60)) == 1);
}

TEST_CASE("A preview that is asked for wrongly makes no sound", "[engine][MID-28]")
{
    Rig rig;
    const TrackId other = rig.project.add_midi_track("Other"); // sends nowhere
    rig.update();
    CHECK_FALSE(rig.engine.preview_note(rig.track, 128, 100));
    CHECK_FALSE(rig.engine.preview_note(rig.track, 60, 0));
    // A track the engine does not have, and one with no output, are ignored.
    CHECK(rig.engine.preview_note(TrackId{9999}, 60, 100));
    CHECK(rig.engine.preview_note(other, 60, 100));
    rig.run(2 * preview_frames);
    CHECK(rig.synth().empty());
    CHECK(rig.drums().empty());
    // Velocities above 127 are held to it.
    REQUIRE(rig.engine.preview_note(rig.track, 61, 255));
    rig.run(64);
    CHECK(rig.synth() == std::vector<Ev>{on(2 * preview_frames, 2, 61, 127)});
}

TEST_CASE("A previewed note ends where it began when the track's output changes, or the track goes",
          "[engine][MID-28][MID-11]")
{
    SECTION("the output changes")
    {
        Rig rig;
        rig.update();
        REQUIRE(rig.engine.preview_note(rig.track, 64, 90));
        rig.run(640);
        rig.project.set_track_midi_output(rig.track, MidiOutputTarget{.port = "Drums", .channel = 1});
        rig.update();
        rig.run(640);
        CHECK(rig.synth() == std::vector<Ev>{on(0, 2, 64, 90), off(640, 2, 64)});
        CHECK(rig.drums().empty());
        rig.run(2 * preview_frames);
        CHECK(rig.synth().size() == 2);
        CHECK(rig.drums().empty());
    }
    SECTION("the track is removed")
    {
        Rig rig;
        const TrackId other = rig.project.add_midi_track("Other");
        (void)other;
        rig.update();
        REQUIRE(rig.engine.preview_note(rig.track, 64, 90));
        rig.run(640);
        rig.project.remove_track(rig.track);
        rig.update();
        rig.run(2 * preview_frames);
        CHECK(rig.synth() == std::vector<Ev>{on(0, 2, 64, 90), off(640, 2, 64)});
    }
}

TEST_CASE("A pitch previewed while a clip plays it starts again, and ends with the last of the two",
          "[engine][MID-28][MID-11]")
{
    Rig rig;
    // The preview's end falls inside the clip's note, or after it.
    const bool clip_ends_first = GENERATE(false, true);
    const Tick length = clip_ends_first ? quarter / 4 : 2 * quarter;
    const ClipId clip = rig.clip(0, {note(64, 0, length)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(128);
    REQUIRE(rig.engine.preview_note(rig.track, 64, 90));
    rig.run(sample_rate + 1'000);

    const std::uint64_t end = clip_ends_first ? 128 + preview_frames : frame_of(length);
    CHECK(rig.synth()
          == std::vector<Ev>{on(0, 2, 64), off(128, 2, 64), on(128, 2, 64, 90), off(end, 2, 64)});
}

TEST_CASE("The notes of a clip and the end of a preview leave in the order of their frames",
          "[engine][MID-28][SYNC-6]")
{
    Rig rig(8'192);
    // At 120 BPM a quarter note is 24 000 frames: the preview's end, at frame
    // 12 000, falls between two notes of the same block.
    const ClipId clip = rig.clip(0, {note(60, quarter / 2 - quarter / 12, quarter / 24),
                                     note(62, quarter / 2 + quarter / 24, quarter / 24)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    REQUIRE(rig.engine.preview_note(rig.track, 72, 90));
    rig.run(3 * 8'192);
    CHECK(rig.synth()
          == std::vector<Ev>{on(0, 2, 72, 90), on(10'000, 2, 60), off(11'000, 2, 60),
                             off(12'000, 2, 72), on(13'000, 2, 62), off(14'000, 2, 62)});
}

TEST_CASE("A previewed note is also ended when the engine is released, and by a stopped transport",
          "[engine][MID-28][MID-11]")
{
    SECTION("released")
    {
        Rig rig;
        rig.update();
        REQUIRE(rig.engine.preview_note(rig.track, 64, 90));
        rig.run(640);
        const std::uint64_t released_at = rig.device.frames_run();
        rig.engine.release();
        rig.run(64 * 4);
        const auto events = rig.synth();
        REQUIRE(events.size() == 2);
        CHECK(events[1].pitch == 64);
        CHECK_FALSE(events[1].on);
        CHECK(events[1].frame >= released_at);
        CHECK(events[1].frame < released_at + 64);
    }
    SECTION("the transport stops while a clip plays")
    {
        Rig rig;
        const ClipId clip = rig.clip(0, {note(60, 0, 3 * quarter)});
        rig.update();
        REQUIRE(rig.engine.launch_clip(rig.track, clip));
        rig.run(640);
        REQUIRE(rig.engine.preview_note(rig.track, 72, 90));
        rig.run(640);
        rig.engine.transport().stop();
        rig.run(2 * preview_frames);
        std::size_t on_72 = 0;
        std::size_t off_72 = 0;
        for (const Ev& event : rig.synth()) {
            if (event.pitch == 72) {
                (event.on ? on_72 : off_72) += 1;
            }
        }
        CHECK(on_72 == 1);
        CHECK(off_72 == 1);
    }
}
