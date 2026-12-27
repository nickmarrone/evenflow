// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording while the loop range goes round (REC-22, TAKE-3): each pass is a take, and the last
// one that is whole is on the track. Scenario 46 in the engine.

#include "recording_bench.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/takes.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

using namespace evenflow::test;

namespace {

void loop(Bench& bench, Tick start, Tick end)
{
    bench.project().set_loop_range({.start = start, .end = end});
    bench.project().set_loops(true);
    bench.session->editor().hand_over();
    bench.run(256);
}

std::size_t frames_of(double ticks, double bpm)
{
    return static_cast<std::size_t>(ticks / static_cast<double>(beat) * 60.0 / bpm * 48'000.0);
}

// All takes of the track, from the oldest on: here each lies over the one before.
std::vector<TimelineClip> takes_of(Bench& bench, TrackId track)
{
    std::vector<TimelineClip> all;
    for (const auto& row : bench.project().track(track).takes) {
        all.insert(all.end(), row.begin(), row.end());
    }
    return all;
}

struct Keys {
    Bench bench;
    TrackId keys{};

    explicit Keys(std::uint32_t buffer = 128) : bench(buffer)
    {
        set_midi_inputs(bench.engine, {{.name = "Keyboard"}});
        set_midi_outputs(bench.engine, {{.name = "Out"}});
        (void)bench.session->editor().edit("Keys", [&] {
            keys = bench.project().add_midi_track("Keys");
            bench.project().set_track_midi_input(keys, MidiInputSource{.port = "Keyboard"});
            bench.project().set_track_midi_output(keys, MidiOutputTarget{.port = "Out", .channel = 1});
        });
        bench.run(256);
        bench.engine.recorder().arm(keys, true);
    }
    // At 120 BPM, in beats since the start as they are played, round after round.
    void note(double from, double to, std::uint8_t pitch)
    {
        const auto at = [&](double beats) {
            return bench.started + static_cast<std::uint64_t>(beats * 24'000.0)
                   + bench.device->output_latency_frames();
        };
        bench.device->send_midi(0, at(from), MidiMessage::note_on(0, pitch, 90));
        bench.device->send_midi(0, at(to), MidiMessage::note_off(0, pitch));
    }
    // The beats, since the start, on which that key was heard.
    [[nodiscard]] std::vector<double> heard(std::uint8_t pitch) const
    {
        std::vector<double> beats;
        for (const LoopbackDevice::MidiRecord& event : bench.device->midi_events(0)) {
            if (event.message.is_note_on() && event.message.data1 == pitch) {
                beats.push_back((static_cast<double>(event.frame) - static_cast<double>(bench.started))
                                / 24'000.0);
            }
        }
        return beats;
    }
};

} // namespace

TEST_CASE("A hundred passes lie one over the other to the sample", "[app][REC-22][TAKE-3]")
{
    const std::uint32_t buffer = GENERATE(16u, 441u);
    CAPTURE(buffer);
    constexpr double bpm = 233.7; // where no pass is a whole number of samples
    Bench bench(buffer, {.input = 700, .output = 900}, 0,
                [&](Bench& each) { each.project().set_tempo(Tempo::from_bpm(bpm)); });
    bench.clicks(4 * beat, 1);
    const TrackId track = bench.armed("Voice", "Mic");
    const Tick start = 4 * beat - beat / 3;
    const Tick end = 4 * beat + beat / 3;
    loop(bench, start, end);
    REQUIRE(bench.engine.transport().locate(start));
    bench.run(1);
    bench.start();
    bench.run(frames_of(100.5 * static_cast<double>(end - start), bpm));
    CHECK(bench.stop().written);

    const std::vector<TimelineClip> takes = takes_of(bench, track);
    REQUIRE(takes.size() == 101);
    CHECK(bench.project().track(track).takes.size() == 101);
    const std::vector<std::size_t> clicks = clicks_in(audio(takes[0]).audio->channel(0));
    REQUIRE(clicks.size() >= 100);
    for (std::size_t n = 0; n < 100; ++n) {
        INFO("pass " << n);
        CHECK(takes[n].position == start);
        CHECK(takes[n].end(bench.project().tempo_map()) == end);
        CHECK(audio(takes[n]).file == audio(takes[0]).file);
        CHECK(std::abs(frame_at(takes[n], 4 * beat) - static_cast<double>(clicks[n])) <= 1.0);
    }
    // The last that is whole is there; the one that was broken off is a take only.
    REQUIRE(bench.clips(track).size() == 1);
    const TempoMap& song = bench.project().tempo_map();
    CHECK(bench.clips(track)[0].position == start);
    CHECK(bench.clips(track)[0].end(song) == end);
    CHECK(parts_in_use(bench.project().track(track), takes[99], song)
          == std::vector<TickSpan>{{start, end}});
    CHECK(parts_in_use(bench.project().track(track), takes[100], song).empty());
    CHECK(takes[100].position == start);
    CHECK(takes[100].end(song) < end);
    CHECK(takes[100].broken_off);
    CHECK(std::ranges::count_if(takes, &TimelineClip::broken_off) == 1);
    CHECK_FALSE(bench.clips(track)[0].broken_off);
}

TEST_CASE("Five passes make five takes, of which parts are chosen",
          "[app][REC-22][TAKE-3][TAKE-5][TAKE-6][scenario-46]")
{
    constexpr double bpm = 240.0;
    constexpr Tick four_bars = 16 * beat;
    Bench bench(256, {}, 0, [&](Bench& each) {
        each.project().set_tempo(Tempo::from_bpm(bpm));
        // A slow wave that goes on over the join, and is heard from the Song.
        std::vector<float> wave(6 * second);
        for (std::size_t n = 0; n < wave.size(); ++n) {
            wave[n] = 0.25F * static_cast<float>(std::sin(static_cast<double>(n) * 0.01));
        }
        const std::filesystem::path file = each.folder.path() / "wave.wav";
        write_file(file, float_wav_file(48'000, {wave}));
        (void)each.project().place_clip(
            each.song, each.project().read_audio_clip(file, false, MediaStorage::copy), 0);
    });
    const TrackId track = bench.armed("Voice", "Mic");
    loop(bench, 0, four_bars);
    bench.start();
    bench.run(frames_of(4.5 * static_cast<double>(four_bars), bpm));
    CHECK(bench.stop().message.starts_with("Recorded into the Timeline: Voice, 0:18"));

    Project& project = bench.project();
    const TempoMap& song = project.tempo_map();
    const std::vector<TimelineClip> takes = takes_of(bench, track);
    REQUIRE(takes.size() == 5);
    for (std::size_t n = 0; n < 5; ++n) {
        CHECK(takes[n].position == 0);
        CHECK((takes[n].end(song) == four_bars) == (n < 4));
    }
    const auto used = [&](std::size_t n) {
        return parts_in_use(project.track(track), takes[n], song);
    };
    using Spans = std::vector<TickSpan>;
    CHECK(used(3) == Spans{{0, four_bars}});
    const std::vector<TimelineClip> recorded = bench.clips(track);

    (void)bench.session->editor().edit("Use Take", [&] {
        CHECK(project.use_take(takes[1].id(), 0, four_bars / 2));
    });
    REQUIRE(bench.clips(track).size() == 2);
    CHECK(used(1) == Spans{{0, four_bars / 2}});
    CHECK(used(3) == Spans{{four_bars / 2, four_bars}});
    CHECK(bench.clips(track)[0].crossfade.has_value());

    // The join is heard without a click.
    (void)bench.session->editor().edit("Mute", [&] { project.set_track_mute(bench.song, true); });
    bench.engine.recorder().arm(track, false);
    project.set_loops(false);
    bench.session->editor().hand_over();
    REQUIRE(bench.engine.transport().locate(4 * beat));
    bench.run(4'096);
    bench.sent.clear();
    REQUIRE(bench.engine.transport().play());
    bench.run(2 * second);
    float loudest = 0.0F;
    float steepest = 0.0F;
    for (std::size_t n = 4'097; n < bench.sent.size(); ++n) {
        loudest = std::max(loudest, std::abs(bench.sent[n]));
        steepest = std::max(steepest, std::abs(bench.sent[n] - bench.sent[n - 1]));
    }
    CHECK(loudest > 0.2F);
    CHECK(steepest < 0.01F); // four times what the wave has
    bench.engine.transport().stop();
    bench.run(256);

    CHECK(bench.session->undo()); // Mute
    CHECK(bench.session->undo());
    CHECK(bench.clips(track) == recorded);
    CHECK(bench.session->undo());
    CHECK(bench.clips(track).empty());
    CHECK(takes_of(bench, track).empty());
}

TEST_CASE("A pass that comes from before the range has what is there too, and what is armed later "
          "does not change whether it goes round",
          "[app][REC-22]")
{
    const bool armed_first = GENERATE(true, false);
    CAPTURE(armed_first);
    Bench bench;
    const TrackId track = bench.armed("Voice", "Mic");
    bench.engine.recorder().arm(track, armed_first);
    loop(bench, 2 * beat, 4 * beat);
    bench.record().toggle();
    REQUIRE(bench.engine.transport().play());
    bench.run(second / 2);
    REQUIRE(bench.record().state() == State::records);
    bench.engine.recorder().arm(track, !armed_first);
    bench.run(second);
    bench.engine.recorder().arm(track, true);
    bench.run(second); // 2.5 seconds, or 5 beats
    const Tick now = bench.engine.transport().state().tick;
    CHECK((now < 4 * beat) == armed_first);
    (void)bench.stop();
    if (armed_first) {
        // What was before the range stays beside the pass that is whole.
        REQUIRE_FALSE(bench.clips(track).empty());
        CHECK(bench.clips(track)[0].position == 0);
    }
}

TEST_CASE("Each pass in which notes were played is a take", "[app][REC-22][REC-24][TAKE-3]")
{
    Keys rig;
    loop(rig.bench, 0, 4 * beat);
    rig.bench.start();
    rig.note(1.0, 1.5, 60);
    rig.note(3.0, 5.0, 62);   // over the end of the first pass
    rig.note(13.0, 13.5, 64); // nothing in the third pass, but in the fourth
    rig.note(17.0, 17.5, 65); // and in the fifth, which is broken off
    rig.bench.run(18 * 24'000);
    CHECK(rig.bench.stop().written);
    const std::vector<TimelineClip> takes = takes_of(rig.bench, rig.keys);
    REQUIRE(takes.size() == 3);
    const auto& first = takes[0].clip.midi()->notes;
    REQUIRE(first.size() == 2);
    CHECK(first[1].pitch == 62);
    CHECK(first[1].start + first[1].length == 4 * beat);
    CHECK(takes[1].clip.midi()->notes.size() == 1); // and what was held does not begin again
    CHECK(takes[1].clip.midi()->notes[0].pitch == 64);
    CHECK(takes[2].clip.midi()->notes[0].pitch == 65);
    CHECK(takes[2].broken_off);
    CHECK_FALSE(takes[1].broken_off);
    REQUIRE(rig.bench.clips(rig.keys).size() == 1);
    REQUIRE(rig.bench.clips(rig.keys)[0].clip.midi()->notes.size() == 1);
    CHECK(rig.bench.clips(rig.keys)[0].clip.midi()->notes[0].pitch == 64);
}

TEST_CASE("Notes that are added are heard in the next pass, and make no takes",
          "[app][REC-22][REC-25]")
{
    const bool there = GENERATE(false, true); // a clip
    CAPTURE(there);
    Keys rig;
    if (there) {
        (void)rig.bench.session->editor().edit("Clip", [&] {
            (void)rig.bench.project().create_midi_clip_at(rig.keys, 0, 4 * beat);
        });
    }
    rig.bench.project().set_loop_range({.start = 0, .end = 4 * beat});
    loop(rig.bench, 0, 4 * beat);
    rig.bench.record().set_adds_notes(true);
    rig.bench.device->clear_midi_events();
    rig.bench.start();
    const std::size_t steps = rig.bench.session->history().position();
    rig.note(1.0, 1.5, 60);
    rig.note(2.0, 4.5, 62); // held over the end
    rig.note(5.5, 6.0, 64);
    // The engine gets them a tenth of a second later, by the clock on the wall.
    for (int n = 0; n < 100; ++n) {
        rig.bench.run(24'000 / 10);
        rig.bench.session->editor().hand_over();
    }
    // Nothing is in the Project yet.
    CHECK(rig.bench.session->history().position() == steps);
    CHECK(rig.bench.clips(rig.keys).size() == (there ? 1U : 0U));
    rig.bench.run(second / 2);

    const auto on = [&](std::uint8_t pitch, const std::vector<double>& beats) {
        const std::vector<double> heard = rig.heard(pitch);
        CAPTURE(static_cast<int>(pitch), heard);
        REQUIRE(heard.size() == beats.size());
        for (std::size_t n = 0; n < beats.size(); ++n) {
            CHECK(heard[n] == Catch::Approx(beats[n]).margin(0.02));
        }
    };
    on(60, {1.0, 5.0, 9.0});
    on(62, {2.0, 6.0, 10.0});
    on(64, {5.5, 9.5});
    CHECK(rig.bench.stop().written);
    CHECK(rig.bench.session->history().position() == steps + 1);
    CHECK(rig.bench.project().track(rig.keys).takes.empty());
    REQUIRE(rig.bench.clips(rig.keys).size() == 1);
    CHECK(rig.bench.clips(rig.keys)[0].clip.midi()->notes.size() == 3);
    CHECK(rig.bench.session->undo());
    CHECK(rig.bench.clips(rig.keys).size() == (there ? 1U : 0U));
}

TEST_CASE("With Punch the recording goes round the range, and begins where that does",
          "[app][REC-21][REC-22]")
{
    Bench bench;
    bench.clicks(2 * beat, 1);
    const TrackId track = bench.armed("Voice", "Mic");
    bench.record().set_punches(true);
    loop(bench, 2 * beat, 4 * beat);
    bench.record().toggle();
    REQUIRE(bench.engine.transport().play());
    bench.run(second); // up to the range
    bench.run(5 * second / 2);
    CHECK(bench.stop().written);
    const std::vector<TimelineClip> takes = takes_of(bench, track);
    REQUIRE(takes.size() == 3);
    CHECK(std::ranges::all_of(takes, [](const TimelineClip& take) {
        return take.position == 2 * beat;
    }));
    CHECK(audio(takes[0]).start_tick > beat); // what came in before is there
    CHECK(audio(takes[1]).start_tick == 0);
    const std::vector<std::size_t> clicks = clicks_in(audio(takes[0]).audio->channel(0));
    REQUIRE(clicks.size() == 3);
    for (std::size_t n = 0; n < 3; ++n) {
        CHECK(std::abs(frame_at(takes[n], 2 * beat) - static_cast<double>(clicks[n])) <= 1.0);
    }
    REQUIRE(bench.clips(track).size() == 1);
    CHECK(bench.clips(track)[0].position == 2 * beat);
}
