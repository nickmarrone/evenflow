// SPDX-License-Identifier: AGPL-3.0-or-later

// The Timeline as it plays (TLN-3 to TLN-12, TR-16), without a window, at several buffer
// sizes. What is heard is compared with what a plain, slow reference works out from the
// document (TEST-13).

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <ostream>
#include <random>
#include <string>
#include <tuple>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::add_unity_track;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr std::int64_t rate = 48'000;
constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;
// More than any fade lasts.
constexpr std::size_t fade = 1'000;

// The first frame, counted from tick `from` with the transport running from there at a steady
// tempo, whose position is at or after tick t: from first principles, as in
// midi_playback_test.cpp.
std::int64_t frame_of(Tick t, Tick from, Tempo tempo)
{
    const std::int64_t numerator = (t - from) * 6'000 * rate;
    const std::int64_t denominator = tempo.hundredths_of_bpm() * quarter;
    return (numerator + denominator - 1) / denominator;
}

struct Event {
    std::int64_t frame = 0;
    bool on = false;
    int pitch = 0;
    int velocity = 0;
    friend auto operator<=>(const Event&, const Event&) = default;
};
std::ostream& operator<<(std::ostream& out, const Event& event)
{
    return out << event.frame << (event.on ? " on " : " off ") << event.pitch << " at "
               << event.velocity;
}

// The notes of the track's Timeline up to tick `to`, played from tick `from`.
std::vector<Event> notes_by_hand(const Track& track, Tick from, Tick to, Tempo tempo)
{
    std::vector<Event> events;
    for (const TimelineClip& placed : track.timeline) {
        const MidiClip& clip = *placed.midi_clip;
        if (!clip.active) {
            continue;
        }
        const Tick end = placed.position + placed.plays_for();
        Tick at = placed.position; // of the pass
        // A start marker behind the loop is not heard.
        const bool behind = clip.loop && clip.start >= clip.loop_end();
        for (Tick first = behind ? clip.loop_begin() : clip.start; at < end; first = clip.loop_begin()) {
            const Tick last = clip.loop ? clip.loop_end() : clip.region_end();
            for (const MidiNote& note : clip.notes) {
                if (note.start < first || note.start >= last
                    || at + note.start - first >= end) {
                    continue;
                }
                const Tick begins = at + note.start - first;
                const Tick ends = std::min(at + std::min(note.end(), last) - first, end);
                if (ends <= from || begins >= to) {
                    continue;
                }
                events.push_back({frame_of(std::max(begins, from), from, tempo), true, note.pitch,
                                  note.velocity});
                if (ends < to) {
                    events.push_back({frame_of(ends, from, tempo), false, note.pitch, 0});
                }
            }
            at += last - first;
            if (!clip.loop) {
                break;
            }
        }
    }
    std::ranges::sort(events);
    return events;
}

// A MIDI Track that sends to a port, played by a device with blocks of so many frames.
struct Notes {
    explicit Notes(std::uint32_t block, Tempo tempo = Tempo{})
        : device(engine, {.sample_rate = static_cast<double>(rate),
                          .max_block_frames = block,
                          .input_channels = 0,
                          .output_channels = 2,
                          .midi_output_ports = 1})
    {
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 1});
        project.set_tempo(tempo);
        engine.set_midi_outputs({{"Synth"}});
        engine.transport().set_tempo(tempo);
    }
    ~Notes() { device.stop(); }

    ClipId clip(const std::vector<MidiNote>& notes, Tick length = bar)
    {
        const ClipId id = project.create_midi_clip(track, 0).id;
        project.set_midi_clip_length(id, length);
        for (const MidiNote& note : notes) {
            project.add_midi_note(id, note);
        }
        return id;
    }
    // From tick `from`, which the transport is stopped to go to.
    void play(Tick from)
    {
        engine.update(project);
        if (!device.started()) {
            device.start();
        }
        REQUIRE(engine.transport().locate(from));
        REQUIRE(engine.transport().play());
    }
    [[nodiscard]] std::vector<Event> heard() const
    {
        std::vector<Event> events;
        for (const auto& event : device.midi_events(0)) {
            const bool on = event.message.is_note_on();
            events.push_back({static_cast<std::int64_t>(event.frame), on, event.message.data1,
                              on ? event.message.data2 : 0});
        }
        std::ranges::sort(events);
        return events;
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Notes");
    Engine engine;
    LoopbackDevice device;
};

// An Audio Track and noise two bars long at 120 BPM, for clips of every kind.
struct Sound {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = add_unity_track(project, "Audio");
    std::vector<float> noise;
    ClipId source{};

    Sound()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        std::minstd_rand random(7);
        for (int n = 0; n < 4 * rate; ++n) {
            // Never 0, so that what sounds is told from what does not.
            const float value = 0.1F + 0.3F * static_cast<float>(random() % 1000) / 1000.0F;
            noise.push_back(random() % 2 == 0 ? value : -value);
        }
        const auto file =
            sources.write("noise.wav", float_wav_file(static_cast<std::uint32_t>(rate), {noise}));
        source = project.import_audio_clip(track, 0, file, true).id;
        project.set_clip_anchors(source, {{.sample = 0, .tick = 0},
                                          {.sample = noise.size(), .tick = 2 * bar}});
        project.set_clip_source_tempo(source, Tempo::from_bpm(120.0));
        project.set_clip_tick_region(source, 0, 2 * bar);
        project.set_clip_loop(source, false);
        project.set_clip_declick(source, false);
    }
    [[nodiscard]] std::vector<float> render(std::size_t frames, std::uint32_t block,
                                            Tick from = 0) const
    {
        Engine engine;
        engine.transport().set_tempo(project.tempo());
        engine.update(project);
        OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                          .max_block_frames = block,
                                          .output_channels = 2});
        REQUIRE(engine.transport().locate(from));
        REQUIRE(engine.transport().play());
        return renderer.render(frames)[0];
    }
};

std::size_t first_difference(const std::vector<float>& a, const std::vector<float>& b)
{
    const auto at = std::ranges::mismatch(a, b);
    return static_cast<std::size_t>(at.in1 - a.begin());
}

} // namespace

TEST_CASE("Notes of the Timeline start and end on their samples, from wherever it plays",
          "[engine][TLN-3][TLN-4][TLN-6][TLN-7][TR-16][TEST-13]")
{
    const std::uint32_t block = GENERATE(16U, 128U, 441U, 4096U);
    const Tempo tempo = Tempo::from_bpm(GENERATE(120.0, 97.31, 233.0));
    CAPTURE(block, tempo.hundredths_of_bpm());
    Notes rig(block, tempo);
    std::mt19937 random(block);
    const auto up_to = [&](Tick most) {
        return static_cast<Tick>(random() % static_cast<std::uint64_t>(most));
    };
    Tick at = up_to(quarter);
    while (at < 12 * bar) {
        std::vector<MidiNote> notes;
        for (int pitch = 40; pitch < 46; ++pitch) {
            const Tick start = up_to(bar - 100);
            notes.push_back({.pitch = static_cast<std::uint8_t>(pitch),
                             .start = start,
                             .length = 1 + up_to(bar - start),
                             .velocity = static_cast<std::uint8_t>(1 + up_to(126))});
        }
        const ClipId source = rig.clip(notes);
        const ClipId placed = rig.project.copy_to_timeline(source, rig.track, at);
        rig.project.set_midi_clip_loop(placed, false);
        const Tick start = up_to(bar / 2);
        rig.project.set_midi_clip_region(placed, start, start + 1 + up_to(bar - start - 1));
        if (random() % 2 == 0) {
            const Tick from = up_to(bar / 2);
            rig.project.set_midi_clip_loop(placed, true, from, 1'000 + up_to(bar / 2));
            rig.project.set_timeline_length(placed, 1 + up_to(3 * bar));
        }
        const auto& clips = rig.project.track(rig.track).timeline;
        // Every third touches the one before.
        at = clips.back().end(tempo) + (random() % 3 == 0 ? 0 : up_to(bar));
    }
    rig.project.set_clip_active(rig.project.track(rig.track).timeline[1].id(), false);

    const Tick from = GENERATE(Tick{0}, 5 * quarter / 3, 3 * bar + 1, 6 * bar + 12'345);
    const auto frames = static_cast<std::size_t>(frame_of(from + 3 * bar, from, tempo));
    rig.play(from);
    rig.device.step(frames);
    const std::vector<Event> expected =
        notes_by_hand(rig.project.track(rig.track), from, from + 4 * bar, tempo);
    std::vector<Event> in_time;
    std::ranges::copy_if(expected, std::back_inserter(in_time), [&](const Event& event) {
        return event.frame < static_cast<std::int64_t>(frames);
    });
    CHECK(rig.heard() == in_time);
}

TEST_CASE("A note held where the Timeline starts to play sounds, and one that is over does not",
          "[engine][TR-16]")
{
    Notes rig(128);
    const ClipId source =
        rig.clip({{.pitch = 50, .start = 0, .length = quarter, .velocity = 80},
                  {.pitch = 60, .start = 100, .length = bar - 100, .velocity = 90}});
    const ClipId placed = rig.project.copy_to_timeline(source, rig.track, bar);
    rig.project.set_midi_clip_loop(placed, false);
    rig.play(bar + 2 * quarter);
    rig.device.step(static_cast<std::size_t>(2 * rate));
    CHECK(rig.heard()
          == std::vector<Event>{{0, true, 60, 90},
                                {frame_of(2 * quarter, 0, Tempo{}), false, 60, 0}});
}

TEST_CASE("Audio on the Timeline starts and ends on its samples, whatever its kind",
          "[engine][TLN-3][TLN-6][TLN-7][TLN-12][AUD-34][TEST-13]")
{
    const std::uint32_t block = GENERATE(16U, 128U, 441U, 4096U);
    CAPTURE(block);
    Sound sound;
    Project& project = sound.project;
    // At its own speed each plays its file, frame by frame (AUD-32).
    struct Placed {
        Tick at = 0;
        std::int64_t frames = 0;
        std::int64_t first = 0; // of the file
    };
    std::vector<Placed> placed;
    for (const int kind : {0, 1, 2}) {
        const Tick at = kind * bar + 7'001 * (kind + 1);
        const ClipId clip = project.copy_to_timeline(sound.source, sound.track, at);
        if (kind == 0) {
            project.set_clip_stretch(clip, false);
            project.set_clip_region(clip, 1'000, 41'003);
            placed.push_back({at, 40'003, 1'000});
        } else {
            project.set_clip_stretch_mode(
                clip, kind == 1 ? StretchMode::repitch : StretchMode::high_quality);
            const Tick length = 3 * quarter + 1'234;
            project.set_clip_tick_region(clip, quarter, quarter + length);
            placed.push_back({at, frame_of(at + length, 0, Tempo{}) - frame_of(at, 0, Tempo{}),
                              rate / 2});
        }
    }
    const auto check = [&](Tick from) {
        const std::vector<float> heard =
            sound.render(static_cast<std::size_t>(9 * rate), block, from);
        std::vector<bool> any(heard.size(), false);
        for (const Placed& clip : placed) {
            const std::int64_t begins = frame_of(clip.at, 0, Tempo{}) - frame_of(from, 0, Tempo{});
            for (std::int64_t n = 0; n < clip.frames + static_cast<std::int64_t>(fade); ++n) {
                const std::int64_t frame = begins + n;
                if (frame < 0 || frame >= static_cast<std::int64_t>(heard.size())) {
                    continue;
                }
                any[static_cast<std::size_t>(frame)] = true;
                // Where it starts in the middle it fades in.
                if (n >= clip.frames || (begins < 0 && frame < static_cast<std::int64_t>(fade))) {
                    continue;
                }
                const float expected = sound.noise[static_cast<std::size_t>(clip.first + n)];
                if (std::abs(heard[static_cast<std::size_t>(frame)] - expected) > 1.0e-6F) {
                    FAIL("from " << from << ": the clip at " << clip.at << " differs in frame "
                                 << n);
                }
            }
        }
        for (std::size_t n = 0; n < heard.size(); ++n) {
            if (!any[n] && heard[n] != 0.0F) {
                FAIL("from " << from << ": something sounds in frame " << n);
            }
        }
    };
    check(0);
    check(quarter);
    check(bar + 3 * quarter);
    check(3 * bar);
}

TEST_CASE("Where the tempo is higher, a clip in time ends as the next begins", "[engine][TLN-5]")
{
    Sound sound;
    const ClipId first = sound.project.copy_to_timeline(sound.source, sound.track, 0);
    sound.project.set_clip_stretch(first, false);
    sound.project.set_clip_region(first, 0, static_cast<std::size_t>(rate));
    const ClipId second = sound.project.copy_to_timeline(sound.source, sound.track, 2 * quarter);
    sound.project.set_clip_stretch(second, false);
    sound.project.set_clip_region(second, 100, 5'000);
    sound.project.set_tempo(Tempo::from_bpm(240.0));
    const std::vector<float> heard = sound.render(static_cast<std::size_t>(rate), 128);
    CHECK(heard[23'999] == sound.noise[23'999]);
    CHECK(heard[24'000 + fade] == sound.noise[100 + fade]);
    CHECK(heard[24'000 + 4'900 + fade] == 0.0F);
    CHECK(sound.project.track(sound.track).timeline[0].plays_for() == rate);
}

TEST_CASE("A clip that is cut in the document sounds the same, bit for bit",
          "[engine][TLN-8][TED-7]")
{
    enum class Kind { by_frames, repitch, high_quality, loop };
    const Kind kind = GENERATE(Kind::by_frames, Kind::repitch, Kind::high_quality, Kind::loop);
    const std::uint32_t block = GENERATE(128U, 441U);
    CAPTURE(static_cast<int>(kind), block);
    Sound sound;
    Project& project = sound.project;
    project.set_tempo(Tempo::from_bpm(131.0));
    const Tick at = quarter + 77;
    const ClipId whole = project.copy_to_timeline(sound.source, sound.track, at);
    if (kind == Kind::by_frames) {
        project.set_clip_stretch(whole, false);
        project.set_clip_region(whole, 500, 190'000);
    } else {
        project.set_clip_stretch_mode(whole, kind == Kind::repitch ? StretchMode::repitch
                                                                   : StretchMode::high_quality);
    }
    if (kind == Kind::loop) {
        project.set_clip_loop(whole, true, quarter, bar);
        project.set_timeline_length(whole, 3 * bar);
    }
    const auto frames = static_cast<std::size_t>(7 * rate);
    const std::vector<float> before = sound.render(frames, block);
    const std::vector<float> before_middle = sound.render(frames, block, 2 * bar);

    // In three.
    const Tick cut = 5 * quarter + 4'321;
    const auto cut_at = [&](ClipId clip, Tick after) {
        const TimelineClip placed = *project.find_clip(clip)->timeline;
        const std::int64_t all = placed.plays_for();
        if (kind == Kind::by_frames) {
            const auto in = static_cast<std::size_t>(
                TickRate(static_cast<std::uint32_t>(rate), project.tempo())
                    .samples_until({.tick = placed.position}, placed.position + after));
            const std::size_t start = placed.clip->start;
            const std::size_t end = *placed.clip->end;
            project.set_clip_region(clip, start, start + in);
            const ClipId rest =
                project.copy_to_timeline(clip, sound.track, placed.position + after);
            project.set_clip_region(rest, start + in, end);
            return rest;
        }
        if (kind == Kind::loop) {
            project.set_timeline_length(clip, after);
            const ClipId rest =
                project.copy_to_timeline(clip, sound.track, placed.position + after);
            Tick start = placed.clip->start_tick + after;
            const Tick begin = *placed.clip->loop_start;
            const Tick length = *placed.clip->loop_length;
            if (start >= begin + length) {
                start = begin + (start - begin) % length;
            }
            project.set_clip_tick_region(rest, start, 2 * bar);
            project.set_timeline_length(rest, all - after);
            return rest;
        }
        const Tick start = placed.clip->start_tick;
        project.set_clip_tick_region(clip, start, start + after);
        const ClipId rest = project.copy_to_timeline(clip, sound.track, placed.position + after);
        project.set_clip_tick_region(rest, start + after, start + all);
        return rest;
    };
    const ClipId rest = cut_at(whole, cut);
    (void)cut_at(rest, 1'000);
    REQUIRE(project.track(sound.track).timeline.size() == 3);
    CHECK(first_difference(sound.render(frames, block), before) == frames);
    CHECK(first_difference(sound.render(frames, block, 2 * bar), before_middle) == frames);

    // With another setting it is a clip of its own.
    project.set_clip_gain_db(rest, -20.0);
    CHECK(first_difference(sound.render(frames, block), before) < frames);
}

TEST_CASE("A note across a cut sounds on, and one across two clips does not", "[engine][TLN-8]")
{
    Notes rig(441);
    const ClipId source =
        rig.clip({{.pitch = 60, .start = quarter, .length = 2 * quarter, .velocity = 90}});
    const ClipId first = rig.project.copy_to_timeline(source, rig.track, 0);
    rig.project.set_midi_clip_loop(first, false);
    rig.project.set_midi_clip_region(first, 0, 2 * quarter);
    const ClipId second = rig.project.copy_to_timeline(first, rig.track, 2 * quarter);
    rig.project.set_midi_clip_region(second, 2 * quarter, bar);
    rig.play(0);
    rig.device.step(static_cast<std::size_t>(3 * rate));
    CHECK(rig.heard()
          == std::vector<Event>{{rate / 2, true, 60, 90}, {3 * rate / 2, false, 60, 0}});
    rig.device.clear_midi_events();

    // Now the second plays other notes.
    REQUIRE(rig.engine.transport().stop());
    rig.project.add_midi_note(second, {.pitch = 70, .start = 0, .length = 10, .velocity = 1});
    rig.device.step(441);
    const auto frame = static_cast<std::int64_t>(rig.device.frames_run());
    rig.play(0);
    rig.device.step(static_cast<std::size_t>(3 * rate));
    CHECK(rig.heard()
          == std::vector<Event>{{frame + rate / 2, true, 60, 90}, {frame + rate, false, 60, 0}});
}

TEST_CASE("An edit elsewhere leaves what plays on the Timeline alone, and a move moves it",
          "[engine][TLN-1][RT-2]")
{
    Notes rig(128);
    const ClipId source =
        rig.clip({{.pitch = 60, .start = 0, .length = 3 * quarter, .velocity = 90}});
    const ClipId clip = rig.project.copy_to_timeline(source, rig.track, 0);
    rig.project.set_midi_clip_loop(clip, false);
    rig.play(0);
    rig.device.step(static_cast<std::size_t>(rate / 2));
    rig.project.set_clip_name(clip, "Verse");
    rig.engine.update(rig.project);
    // The clip in the Slot is another one.
    rig.project.set_midi_clip_region(source, quarter, bar);
    rig.engine.update(rig.project);
    rig.device.step(static_cast<std::size_t>(rate / 4));
    CHECK(rig.heard() == std::vector<Event>{{0, true, 60, 90}});

    // Trimmed at its front it goes on.
    rig.project.set_midi_clip_region(clip, 0, 2 * quarter);
    rig.engine.update(rig.project);
    rig.device.step(static_cast<std::size_t>(rate));
    CHECK(rig.heard().size() == 2);
    CHECK(rig.heard().back() == Event{rate, false, 60, 0});

    // Taken away while it plays, its notes end.
    REQUIRE(rig.engine.transport().stop());
    rig.device.step(128);
    rig.device.clear_midi_events();
    rig.play(0);
    rig.device.step(1'280);
    rig.project.remove_clip(clip);
    rig.engine.update(rig.project);
    const auto gone = static_cast<std::int64_t>(rig.device.frames_run());
    rig.device.step(1'280);
    REQUIRE(rig.heard().size() == 2);
    CHECK(rig.heard().back() == Event{gone, false, 60, 0});
}

TEST_CASE("An edit of another track does not change a sample of what plays",
          "[engine][TLN-1][RT-2]")
{
    Sound sound;
    const StretchMode mode = GENERATE(StretchMode::repitch, StretchMode::high_quality);
    sound.project.set_tempo(Tempo::from_bpm(101.0));
    const ClipId clip = sound.project.copy_to_timeline(sound.source, sound.track, 1'000);
    sound.project.set_clip_stretch_mode(clip, mode);
    const TrackId other = sound.project.add_audio_track("Other");
    const auto render = [&](bool edits) {
        Engine engine;
        engine.transport().set_tempo(sound.project.tempo());
        engine.update(sound.project);
        OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                          .max_block_frames = 128,
                                          .output_channels = 2});
        REQUIRE(engine.transport().play());
        std::vector<float> heard;
        for (int n = 0; n < 40; ++n) {
            const auto part = renderer.render(4'000)[0];
            heard.insert(heard.end(), part.begin(), part.end());
            if (edits) {
                sound.project.rename_track(other, "Other " + std::to_string(n));
                engine.update(sound.project);
            }
        }
        return heard;
    };
    const std::vector<float> alone = render(false);
    CHECK(first_difference(render(true), alone) == alone.size());
}

TEST_CASE("A launch in the Grid takes its track over on its sample, and the others play on",
          "[engine][GRID-61][GRID-62]")
{
    Notes rig(441);
    rig.project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::one_bar});
    const ClipId held =
        rig.clip({{.pitch = 60, .start = 0, .length = 4 * bar, .velocity = 90}}, 4 * bar);
    (void)rig.project.copy_to_timeline(held, rig.track, 0);
    (void)rig.project.copy_to_timeline(held, rig.track, 4 * bar);
    const ClipId launched =
        rig.clip({{.pitch = 70, .start = 0, .length = quarter, .velocity = 80}});
    rig.project.set_midi_clip_loop(launched, false);
    rig.play(0);
    rig.device.step(1'000);
    REQUIRE(rig.engine.launch_clip(rig.track, launched));
    rig.device.step(static_cast<std::size_t>(12 * rate));
    CHECK(rig.heard()
          == std::vector<Event>{{0, true, 60, 90},
                                {2 * rate, false, 60, 0},
                                {2 * rate, true, 70, 80},
                                {2 * rate + rate / 2, false, 70, 0}});
}

TEST_CASE("Stop returns to where playing began, and then to the start", "[engine][TR-21][TR-2]")
{
    Transport transport;
    transport.prepare(static_cast<std::uint32_t>(rate));
    const auto tick = [&] {
        (void)transport.process(64);
        return transport.state().tick;
    };
    REQUIRE(transport.locate(3 * bar));
    CHECK(tick() == 3 * bar);
    REQUIRE(transport.play());
    (void)transport.process(4'800);
    REQUIRE(transport.stop());
    const Tick stopped = tick();
    CHECK(stopped > 3 * bar);
    // Played on from there, that is where it goes back to.
    REQUIRE(transport.play());
    (void)transport.process(4'800);
    REQUIRE(transport.stop());
    CHECK(tick() > stopped);
    REQUIRE(transport.stop());
    CHECK(tick() == stopped);
    REQUIRE(transport.stop());
    CHECK(tick() == 0);
    REQUIRE(transport.stop());
    CHECK(tick() == 0);
}
