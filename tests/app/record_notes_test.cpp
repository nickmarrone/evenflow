// SPDX-License-Identifier: AGPL-3.0-or-later

// Notes recorded into the Timeline (REC-23 to REC-25, REC-12, TRK-39): played to what is
// heard, which is as late as the device's outputs and what plugins hold back.

#include "recording_bench.hpp"
#include "../support/device.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

using namespace evenflow::test;

namespace {

// At 120 BPM.
constexpr std::uint64_t beat_frames = 24'000;

// A MIDI Track "Keys", armed, that takes the one port there is and plays to "Out".
struct Notes {
    Bench bench;
    TrackId keys{};

    explicit Notes(std::uint32_t buffer = 128, const LoopbackDevice::Latency& latency = {},
                   double offset_ms = 0.0)
        : bench(buffer, latency)
    {
        set_midi_inputs(bench.engine, {{.name = "Keyboard", .offset_ms = offset_ms}});
        set_midi_outputs(bench.engine, {{.name = "Out"}});
        (void)bench.session->editor().edit("Keys", [&] {
            keys = project().add_midi_track("Keys");
            project().set_track_midi_input(keys, MidiInputSource{.port = "Keyboard"});
            project().set_track_midi_output(keys, MidiOutputTarget{.port = "Out", .channel = 1});
        });
        bench.run(256);
        bench.engine.recorder().arm(keys, true);
    }
    Project& project() { return bench.project(); }
    // Presses or lets go of a key when that place of the song is heard, in beats since start().
    void key(double beats, std::uint8_t pitch, std::uint8_t velocity)
    {
        const auto heard = static_cast<std::int64_t>(bench.started)
                           + static_cast<std::int64_t>(beats * static_cast<double>(beat_frames))
                           + bench.device->output_latency_frames();
        bench.device->send_midi(0, static_cast<std::uint64_t>(heard),
                                velocity > 0 ? MidiMessage::note_on(0, pitch, velocity)
                                             : MidiMessage::note_off(0, pitch));
    }
    void note(double from, double to, std::uint8_t pitch, std::uint8_t velocity = 90)
    {
        key(from, pitch, velocity);
        key(to, pitch, 0);
    }
    // A clip of so many beats on the Timeline with a note on each.
    ClipId clip(Tick at, int beats, std::uint8_t pitch)
    {
        ClipId made{};
        (void)bench.session->editor().edit("Clip", [&] {
            made = project().create_midi_clip_at(keys, at, beats * beat);
            for (int n = 0; n < beats; ++n) {
                project().add_midi_note(made, {.pitch = pitch, .start = n * beat, .length = beat / 2});
            }
        });
        bench.run(256);
        return made;
    }
    const std::vector<TimelineClip>& clips() { return bench.clips(keys); }
};

// The notes of a clip, where they are in the song.
std::vector<MidiNote> in_song(const TimelineClip& clip)
{
    REQUIRE(clip.clip.midi() != nullptr);
    std::vector<MidiNote> notes = clip.clip.midi()->notes;
    for (MidiNote& note : notes) {
        note.start += clip.position - clip.clip.midi()->start;
    }
    return notes;
}

// A sample at 120 BPM.
constexpr Tick sample = ticks_per_quarter_note / static_cast<Tick>(beat_frames) + 1;

bool near(Tick a, Tick b)
{
    return std::abs(a - b) <= sample;
}

} // namespace

TEST_CASE("A note played on a beat that is heard is on that beat",
          "[app][REC-12][REC-23][TRK-39][TEST-18]")
{
    const std::uint32_t buffer = GENERATE(16u, 128u, 441u, 4096u);
    const double offset = GENERATE(0.0, 5.0, -5.0); // of the port (SYNC-3)
    CAPTURE(buffer, offset);
    Notes rig(buffer, {.input = 2'000, .output = 5'000}, offset);
    rig.bench.start();
    rig.note(1.0, 1.5, 60, 100);
    rig.note(2.0, 4.0, 64, 1);
    rig.note(2.0, 2.25, 67, 127);
    rig.bench.run(5 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    CHECK(rig.clips().front().position == 0);
    CHECK(rig.clips().front().clip->name == "Keys 1");
    const std::vector<MidiNote> notes = in_song(rig.clips().front());
    REQUIRE(notes.size() == 3);
    const Tick moved = static_cast<Tick>(offset * 48.0 / static_cast<double>(beat_frames)
                                         * static_cast<double>(beat));
    CHECK(near(notes[0].start, beat + moved));
    CHECK(near(notes[0].length, beat / 2));
    CHECK(notes[0].velocity == 100);
    CHECK(notes[1].pitch == 64);
    CHECK(near(notes[1].start, 2 * beat + moved));
    CHECK(near(notes[1].length, 2 * beat));
    CHECK(notes[1].velocity == 1);
    CHECK(near(notes[2].start, 2 * beat + moved));
    CHECK(near(notes[2].length, beat / 4));
}

TEST_CASE("Notes that CV makes are recorded where they are in the song", "[app][TOOL-52][REC-23]")
{
    Notes rig(GENERATE(16u, 128u, 441u), {.input = 2'000, .output = 5'000});
    (void)rig.bench.session->editor().edit("Patch", [&] {
        const ModulatorId lfo = rig.project().add_lfo();
        rig.project().set_lfo(lfo, {.waveform = LfoWaveform::square,
                                    .synced = true,
                                    .cycle = {.bars = 0, .note = 4}});
        (void)rig.project().add_offset(
            lfo, NotesJackDestination{.to = rig.keys, .jack = NotesJack::gate}, 1.0);
    });
    rig.bench.start();
    rig.bench.run(4 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    const std::vector<MidiNote> notes = in_song(rig.clips().front());
    REQUIRE(notes.size() >= 4);
    for (std::size_t n = 0; n < 4; ++n) {
        CAPTURE(n);
        CHECK(near(notes[n].start, static_cast<Tick>(n) * beat));
        CHECK(near(notes[n].length, beat / 2));
        CHECK(notes[n].pitch == 60);
        CHECK(notes[n].velocity == 100);
    }
}

TEST_CASE("Notes placed as heard lie later by as much as they were heard later", "[app][REC-13]")
{
    const bool heard = GENERATE(true, false);
    CAPTURE(heard);
    Notes rig(128, {.input = 2'000, .output = 5'000});
    (void)rig.bench.session->editor().edit("Place", [&] {
        rig.project().set_placed_as_heard(rig.keys, true);
        rig.project().set_track_midi_input(
            rig.keys,
            MidiInputSource{.monitor = heard ? InputMonitor::automatic : InputMonitor::off});
    });
    rig.bench.start();
    rig.note(1.0, 1.5, 60);
    rig.bench.run(4 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    const std::vector<MidiNote> notes = in_song(rig.clips().front());
    REQUIRE(notes.size() == 1);
    // One buffer after it arrived, and what the outputs take.
    const auto later = static_cast<Tick>(5'128.0 / static_cast<double>(beat_frames)
                                         * static_cast<double>(beat));
    CHECK(near(notes[0].start, beat + (heard ? later : 0)));
    CHECK(near(notes[0].length, beat / 2));
}

TEST_CASE("An edit while a key is held leaves its note in one piece", "[app][REC-23]")
{
    Notes rig;
    rig.bench.start();
    rig.note(1.0, 3.0, 60);
    for (int n = 1; n <= 8; ++n) {
        rig.bench.run(beat_frames / 2);
        (void)rig.bench.session->editor().edit("Volume", [&] {
            rig.project().set_track_volume(rig.keys, -0.5 * n);
        });
    }
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    const auto& notes = rig.clips()[0].clip.midi()->notes;
    REQUIRE(notes.size() == 1);
    CHECK(std::abs(static_cast<double>(notes[0].length - 2 * beat)) < 0.01 * beat);
}

TEST_CASE("What is played to the last beat is recorded though it comes in after the end",
          "[app][REC-17][REC-23]")
{
    Notes rig(256, {.input = 100, .output = 9'000});
    rig.bench.start();
    rig.bench.run(2 * beat_frames - 256);
    rig.key(1.9, 60, 100); // which is heard after the transport has stopped
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    const std::vector<MidiNote> notes = in_song(rig.clips().front());
    REQUIRE(notes.size() == 1);
    CHECK(near(notes[0].start, beat * 19 / 10));
    // It is held still, and ends where the recording does.
    CHECK(notes[0].start + notes[0].length == rig.clips().front().end(rig.project().tempo_map()));
}

TEST_CASE("A key held since before the start counts from there, or lies before the clip",
          "[app][REC-20][REC-24]")
{
    Notes rig;
    REQUIRE(rig.bench.engine.transport().play());
    rig.bench.started = rig.bench.device->frames_run();
    rig.key(0.5, 48, 80);        // long before
    rig.note(0.6, 0.7, 50);      // and over before
    rig.key(1.9, 60, 100);       // 50 ms before
    rig.key(3.0, 48, 0);
    rig.key(3.0, 60, 0);
    rig.bench.run(2 * beat_frames);
    rig.bench.record().toggle();
    rig.bench.run(2 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    const TimelineClip& clip = rig.clips().front();
    CHECK(std::abs(clip.position - 2 * beat) < beat / 20);
    const std::vector<MidiNote> notes = in_song(clip);
    REQUIRE(notes.size() == 2);
    CHECK(notes[0].pitch == 48);
    CHECK(near(notes[0].start, beat / 2));
    CHECK(near(notes[0].start + notes[0].length, 3 * beat));
    CHECK(notes[1].pitch == 60);
    CHECK(notes[1].start == clip.position);
    CHECK(near(notes[1].start + notes[1].length, 3 * beat));
}

TEST_CASE("A key held where the position is moved ends there", "[app][REC-18][REC-24]")
{
    Notes rig;
    rig.bench.start();
    rig.key(1.0, 60, 100);
    rig.bench.run(2 * beat_frames - 256);
    rig.bench.engine.transport().locate(16 * beat);
    rig.key(3.0, 60, 0);
    rig.note(3.5, 3.75, 62);
    rig.bench.run(2 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 2);
    const Tick end = rig.clips()[0].end(rig.project().tempo_map());
    CHECK(std::abs(end - 2 * beat) < beat / 10);
    std::vector<MidiNote> notes = in_song(rig.clips()[0]);
    REQUIRE(notes.size() == 1);
    CHECK(near(notes[0].start, beat));
    CHECK(notes[0].start + notes[0].length == end);
    CHECK(rig.clips()[1].position == 16 * beat);
    notes = in_song(rig.clips()[1]);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].pitch == 62);
    CHECK(std::abs(notes[0].start - (17 * beat + beat / 2)) < beat / 10);
}

TEST_CASE("What is recorded takes the place of what was there, or is added to it",
          "[app][REC-15][REC-25][TAKE-1]")
{
    const bool adds = GENERATE(false, true);
    CAPTURE(adds);
    Notes rig;
    (void)rig.clip(0, 2, 40);
    rig.bench.record().set_adds_notes(adds);
    rig.bench.device->clear_midi_events();
    rig.bench.start();
    rig.note(1.25, 1.5, 60);
    rig.note(3.0, 3.5, 62); // where there is no clip
    rig.bench.run(4 * beat_frames);
    CHECK(rig.bench.stop().written);
    const bool sounded = std::ranges::any_of(
        rig.bench.device->midi_events(0), [](const LoopbackDevice::MidiRecord& event) {
            return event.message.is_note_on() && event.message.data1 == 40;
        });
    CHECK(sounded == adds);
    if (!adds) {
        REQUIRE(rig.clips().size() == 1);
        CHECK(rig.clips().front().clip->name == "Keys 1");
        const std::vector<MidiNote> notes = in_song(rig.clips().front());
        REQUIRE(notes.size() == 2);
        CHECK(near(notes[0].start, beat * 5 / 4));
        CHECK(near(notes[1].start, 3 * beat));
        const auto& takes = rig.project().track(rig.keys).takes;
        REQUIRE(takes.size() == 2);
        REQUIRE(takes[0].size() == 1);
        CHECK(in_song(takes[0][0]).size() == 2);
        CHECK(in_song(takes[0][0])[0].pitch == 40);
        REQUIRE(takes[1].size() == 1);
        CHECK(in_song(takes[1][0]) == notes);
        return;
    }
    // What was played alone.
    REQUIRE(rig.project().track(rig.keys).takes.size() == 1);
    REQUIRE(rig.project().track(rig.keys).takes[0].size() == 1);
    CHECK(in_song(rig.project().track(rig.keys).takes[0][0]).size() == 2);
    REQUIRE(rig.clips().size() == 2);
    const std::vector<MidiNote> there = in_song(rig.clips()[0]);
    REQUIRE(there.size() == 3);
    CHECK(there[0] == MidiNote{.pitch = 40, .start = 0, .length = beat / 2, .velocity = 100});
    CHECK(there[1] == MidiNote{.pitch = 40, .start = beat, .length = beat / 2, .velocity = 100});
    CHECK(there[2].pitch == 60);
    CHECK(near(there[2].start, beat * 5 / 4));
    CHECK(rig.clips()[1].position == 2 * beat);
    const std::vector<MidiNote> made = in_song(rig.clips()[1]);
    REQUIRE(made.size() == 1);
    CHECK(near(made[0].start, 3 * beat));
    CHECK(rig.bench.session->undo());
    CHECK(rig.clips().size() == 1);
    CHECK(in_song(rig.clips()[0]).size() == 2);
}

TEST_CASE("The controllers are recorded with the notes, each step of them",
          "[app][MID-43][REC-23][acceptance]")
{
    const std::uint32_t buffer = GENERATE(16u, 441u, 4096u);
    CAPTURE(buffer);
    Notes rig(buffer, {.input = 2'000, .output = 5'000});
    const auto send = [&](double beats, const MidiMessage& message) {
        const auto heard = static_cast<std::int64_t>(rig.bench.started)
                           + static_cast<std::int64_t>(beats * static_cast<double>(beat_frames))
                           + rig.bench.device->output_latency_frames();
        rig.bench.device->send_midi(0, static_cast<std::uint64_t>(heard), message);
    };
    rig.bench.start();
    rig.note(1.0, 3.0, 60);
    for (int n = 0; n <= 100; ++n) {
        send(1.0 + n * 0.01, MidiMessage::pitch_bend(0, 8'192 + n * 81));
        send(1.0 + n * 0.01, MidiMessage::control_change(0, 1, static_cast<std::uint8_t>(n)));
        send(1.004 + n * 0.01, MidiMessage::control_change(0, 1, static_cast<std::uint8_t>(n)));
    }
    send(2.5, MidiMessage::pitch_bend(0, 8'192));
    send(2.6, MidiMessage::program_change(0, 3));
    rig.bench.run(4 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    const MidiClip& made = *rig.clips().front().clip.midi();
    const Tick starts = rig.clips().front().position - made.start;
    CHECK(made.notes.size() == 1);
    REQUIRE(made.controllers.size() == 2);
    const AutomationPoints& bend = made.controllers[0].points();
    REQUIRE(bend.size() == 102);
    CHECK(bend.front().value == 0.0);
    CHECK(bend.back().value == 0.0);
    const AutomationPoints& wheel = made.controllers[1].points();
    REQUIRE(wheel.size() == 101);
    for (std::size_t n = 0; n <= 100; ++n) {
        const Tick due = beat + static_cast<Tick>(n) * beat / 100 - starts;
        CHECK(wheel[n].value == static_cast<double>(n));
        if (n > 0) { // the first is where it is from the start of the clip on
            CHECK(near(wheel[n].tick, due));
            CHECK(bend[n].value == static_cast<double>(n) * 81.0);
            CHECK(near(bend[n].tick, due));
        }
    }
}

TEST_CASE("The expression of each note is recorded with it, thinned",
          "[app][MPE-3][REC-23][TEST-28]")
{
    Notes rig(128, {.input = 2'000, .output = 5'000});
    set_midi_inputs(rig.bench.engine, {{.name = "Keyboard", .mpe = true}});
    rig.bench.run(256);
    rig.bench.start();
    const auto at = [&rig](double beats, const MidiMessage& message) {
        rig.bench.device->send_midi(
            0,
            static_cast<std::uint64_t>(static_cast<std::int64_t>(rig.bench.started)
                                       + static_cast<std::int64_t>(
                                           beats * static_cast<double>(beat_frames))
                                       + rig.bench.device->output_latency_frames()),
            message);
    };
    at(1.0, MidiMessage::note_on(1, 60, 100));
    at(1.0, MidiMessage::note_on(2, 67, 80));
    // The first bends up by 2 of its 48 semitones in one beat, in 100 steps.
    for (int n = 1; n <= 100; ++n) {
        at(1.0 + n / 100.0,
           MidiMessage::pitch_bend(1, MidiMessage::no_bend + 8192 * 2 * n / (48 * 100)));
    }
    at(2.5, MidiMessage::channel_pressure(2, 127));
    at(3.0, MidiMessage::note_off(1, 60, 10));
    at(3.0, MidiMessage::note_off(2, 67, 64));
    rig.bench.run(4 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    const std::vector<MidiNote> notes = in_song(rig.clips().front());
    REQUIRE(notes.size() == 2);
    using Kind = evenflow::engine::NoteExpressionKind;
    CHECK(notes[0].release == 10);
    for (const double beats : {0.0, 0.25, 0.5, 0.75, 1.0, 1.5}) {
        CAPTURE(beats);
        const double due = 2.0 * std::min(beats, 1.0);
        // A cent, and a step of the controller, which is half of one.
        CHECK(std::abs(notes[0].curves.value_at(
                           Kind::bend, static_cast<Tick>(beats * static_cast<double>(beat)))
                       - due)
              < 0.02);
    }
    CHECK(notes[0].curves.points(Kind::bend).size() < 20);
    CHECK(notes[0].curves.points(Kind::pressure).empty());
    CHECK(notes[1].curves.points(Kind::bend).empty());
    CHECK(notes[1].curves.value_at(Kind::pressure, beat) == 0.0);
    CHECK(notes[1].curves.value_at(Kind::pressure, beat * 7 / 4) == 1.0);
}

TEST_CASE("Controllers recorded without a note go to the notes that are there",
          "[app][MID-43][REC-25]")
{
    Notes rig;
    (void)rig.clip(0, 4, 40);
    rig.bench.start();
    const auto wheel = [&](std::uint64_t beats, std::uint8_t value) {
        rig.bench.device->send_midi(0,
                                    rig.bench.started + beats * beat_frames
                                        + rig.bench.device->output_latency_frames(),
                                    MidiMessage::control_change(0, 1, value));
    };
    wheel(1, 20);
    wheel(2, 70);
    rig.bench.run(4 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    const MidiClip& there = *rig.clips().front().clip.midi();
    CHECK(there.notes.size() == 4);
    REQUIRE(there.controllers.size() == 1);
    CHECK(there.controllers[0].value_at(beat + beat / 2) == 20);
    CHECK(there.controllers[0].value_at(3 * beat) == 70);
    CHECK(rig.bench.session->undo());
    CHECK(rig.clips().front().clip.midi()->controllers.empty());
}

TEST_CASE("Where nothing was played the clips stay", "[app][REC-23]")
{
    Notes rig;
    (void)rig.clip(0, 2, 40);
    rig.bench.start();
    rig.bench.run(beat_frames);
    CHECK_FALSE(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    CHECK(in_song(rig.clips()[0]).size() == 2);
}

TEST_CASE("The notes another track plays are recorded on the ticks it has them",
          "[app][REC-12][TRK-39]")
{
    Notes rig(128, {.input = 2'000, .output = 5'000});
    TrackId taker{};
    (void)rig.bench.session->editor().edit("Taker", [&] {
        taker = rig.project().add_midi_track("Taker");
        rig.project().set_track_midi_input(taker, MidiInputSource{.track = rig.keys});
    });
    (void)rig.clip(beat, 3, 45);
    rig.bench.engine.recorder().arm(rig.keys, false);
    rig.bench.engine.recorder().arm(taker, true);
    rig.bench.start();
    rig.bench.run(5 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.bench.clips(taker).size() == 1);
    const std::vector<MidiNote> notes = in_song(rig.bench.clips(taker).front());
    REQUIRE(notes.size() == 3);
    for (std::size_t n = 0; n < 3; ++n) {
        CHECK(near(notes[n].start, static_cast<Tick>(n + 1) * beat));
        CHECK(near(notes[n].length, beat / 2));
    }
    CHECK(rig.clips().size() == 1);
}

TEST_CASE("Sound and notes are recorded together, and are one undo step",
          "[app][REC-10][REC-35]")
{
    Notes rig;
    const TrackId voice = rig.bench.armed("Voice", "Mic");
    const std::size_t steps = rig.bench.session->history().position();
    rig.bench.start();
    rig.note(0.5, 1.0, 60);
    rig.bench.run(beat_frames);
    CHECK_FALSE(rig.bench.session->grid().why_tracks_stay({rig.keys}).empty());
    rig.bench.engine.recorder().arm(rig.keys, false);
    rig.note(1.5, 2.0, 62); // of a track that is not armed any more
    rig.bench.run(2 * beat_frames);
    const RecordModel::Result result = rig.bench.stop();
    CHECK(result.message.find("Keys") != std::string::npos);
    CHECK(result.message.find("Voice") != std::string::npos);
    CHECK(rig.bench.session->history().position() == steps + 1);
    REQUIRE(rig.clips().size() == 1);
    CHECK(in_song(rig.clips()[0]).size() == 1);
    CHECK(rig.bench.clips(voice).size() == 1);
    CHECK(rig.bench.session->undo());
    CHECK(rig.clips().empty());
    CHECK(rig.bench.clips(voice).empty());
}

TEST_CASE("Notes played while it is counted in lie before the clip, or on its start",
          "[app][REC-20][REC-24]")
{
    Notes rig;
    rig.bench.record().set_count_in(1);
    rig.bench.record().toggle();
    rig.bench.started = rig.bench.device->frames_run();
    REQUIRE(rig.bench.engine.transport().locate(4 * beat));
    REQUIRE(rig.bench.engine.transport().play());
    // In beats of the count-in, whose fourth ends where the clip begins.
    rig.note(1.0, 1.5, 48);
    rig.note(3.9, 5.0, 60); // 50 ms early: meant for the start
    rig.note(5.0, 6.0, 62);
    rig.bench.run(8 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    const TimelineClip& clip = rig.clips().front();
    CHECK(clip.position == 4 * beat);
    CHECK(near(clip.clip.midi()->start, 3 * beat)); // as long as what was played before
    const std::vector<MidiNote> notes = in_song(clip);
    REQUIRE(notes.size() == 3);
    CHECK(near(notes[0].start, beat));
    CHECK(notes[0].pitch == 48);
    CHECK(notes[1].start == 4 * beat);
    CHECK(notes[1].pitch == 60);
    CHECK(near(notes[2].start, 5 * beat));
}

TEST_CASE("Notes played before the range alone leave what is there", "[app][REC-20][REC-21]")
{
    Notes rig;
    (void)rig.clip(0, 12, 40);
    (void)rig.bench.session->editor().edit("Range", [&] {
        rig.project().set_loop_range({.start = 4 * beat, .end = 8 * beat});
    });
    rig.bench.run(256);
    rig.bench.record().set_punches(true);
    rig.bench.record().toggle();
    rig.bench.started = rig.bench.device->frames_run();
    REQUIRE(rig.bench.engine.transport().play());
    rig.note(1.0, 1.5, 60);
    const bool inside = GENERATE(false, true);
    if (inside) {
        rig.note(5.0, 6.0, 62);
    }
    rig.note(9.0, 9.5, 64);
    rig.bench.run(11 * beat_frames);
    (void)rig.bench.stop();
    if (!inside) {
        CHECK(rig.clips().size() == 1);
        return;
    }
    REQUIRE(rig.clips().size() == 3);
    CHECK(rig.clips()[1].position == 4 * beat);
    CHECK(rig.clips()[2].position == 8 * beat);
    const std::vector<MidiNote> notes = in_song(rig.clips()[1]);
    REQUIRE(notes.size() == 2);
    CHECK(near(notes[0].start, beat));
    CHECK(near(notes[1].start, 5 * beat));
}

TEST_CASE("Notes for a track with the Grid are a take, and its clips stay", "[app][REC-11]")
{
    Notes rig;
    ClipId loop{};
    (void)rig.bench.session->editor().edit("Loop", [&] {
        loop = rig.project().create_midi_clip(rig.keys, 0).id;
        rig.project().add_midi_note(loop, {.pitch = 36, .start = 0, .length = beat});
        rig.project().set_launch_quantization(LaunchQuantization::none());
    });
    rig.bench.run(256);
    rig.bench.start();
    REQUIRE(rig.bench.engine.launch_clip(rig.keys, loop));
    rig.note(1.0, 1.5, 60);
    rig.bench.run(2 * beat_frames);
    CHECK(rig.bench.stop().written);
    REQUIRE(rig.clips().size() == 1);
    REQUIRE(rig.clips()[0].clip.midi()->notes.size() == 1);
    CHECK(rig.clips()[0].clip.midi()->notes[0].pitch == 36);
    const auto& takes = rig.project().track(rig.keys).takes;
    REQUIRE(takes.size() == 1);
    REQUIRE(takes[0].size() == 1);
    const std::vector<MidiNote> notes = in_song(takes[0][0]);
    REQUIRE(notes.size() == 1);
    CHECK(notes[0].pitch == 60);
    CHECK(near(notes[0].start, beat));
}
