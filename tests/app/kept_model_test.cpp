// SPDX-License-Identifier: AGPL-3.0-or-later

// Keep what was played (REC-38, REC-39).

#include "recording_bench.hpp"
#include "../support/device.hpp"

#include <evenflow/app/kept_model.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

using namespace evenflow::test;

using evenflow::test::set_midi_inputs;

namespace {

constexpr Tick bar = 4 * beat;

KeptModel& kept(Bench& bench)
{
    return bench.session->kept();
}

// Uses it, and gives what it says.
std::string keep(Bench& bench)
{
    kept(bench).keep();
    std::optional<std::string> message;
    bench.run_until([&] {
        if (auto said = kept(bench).take_message()) {
            message = std::move(said);
        }
        return !kept(bench).busy() && message;
    });
    return *message;
}

std::vector<float> phrase(std::size_t frames)
{
    std::minstd_rand random(9);
    std::uniform_real_distribution<float> level(-0.5F, 0.5F);
    std::vector<float> sound(frames);
    std::ranges::generate(sound, [&] { return level(random); });
    sound.front() = 0.4F; // both ends are loud
    sound.back() = 0.4F;
    return sound;
}

// Where in the sound the other begins, sample for sample.
std::optional<std::size_t> place_in(std::span<const float> sound, std::span<const float> other)
{
    const auto found = std::ranges::search(sound, other);
    return found.empty() ? std::nullopt
                         : std::optional(static_cast<std::size_t>(found.begin() - sound.begin()));
}

const AnyClip* in_slot(Bench& bench, TrackId track, std::size_t scene)
{
    const auto& slots = bench.project().track(track).slots;
    return scene < slots.size() && !slots[scene].empty() ? &slots[scene].clip : nullptr;
}

std::size_t clips_in_slots(Bench& bench, TrackId track)
{
    return static_cast<std::size_t>(std::ranges::count_if(
        bench.project().track(track).slots, [](const Slot& slot) { return !slot.empty(); }));
}

void play(Bench& bench, Tick from, std::size_t frames)
{
    bench.engine.transport().locate(from);
    REQUIRE(bench.engine.transport().play());
    bench.run(frames);
}

void stand(Bench& bench, std::size_t frames)
{
    bench.engine.transport().stop();
    bench.run(frames);
}

TrackId armed_keys(Bench& bench)
{
    set_midi_inputs(bench.engine, {{.name = "Keyboard"}});
    TrackId keys{};
    (void)bench.session->editor().edit("Keys", [&] {
        keys = bench.project().add_midi_track("Keys");
        bench.project().set_track_midi_input(keys, MidiInputSource{.port = "Keyboard"});
    });
    bench.run(256);
    bench.engine.recorder().arm(keys, true);
    bench.run(256);
    return keys;
}

void note(Bench& bench, std::uint64_t from, std::uint64_t to, std::uint8_t pitch)
{
    bench.device->send_midi(0, from, MidiMessage::note_on(0, pitch, 90));
    bench.device->send_midi(0, to, MidiMessage::note_off(0, pitch));
}

} // namespace

TEST_CASE("What was played with the transport is kept where it was played, the rest in a Slot",
          "[app][REC-38][scenario-49]")
{
    const std::uint32_t buffer = GENERATE(64U, 512U);
    CAPTURE(buffer);
    Bench bench(buffer, {.input = buffer, .output = buffer, .hidden = 0});
    const TrackId voice = bench.armed("Voice", "Mic");
    // It ends before the transport stops, whose fade would be a sound too.
    const std::vector<float> song = bench.noise(0, 4 * second + second / 2);
    bench.run(second);

    play(bench, bar, 3 * second);
    stand(bench, second / 2);
    const std::vector<float> after = phrase(second);
    bench.by_hand = after;
    bench.run(2 * second);
    CHECK(clips_in_slots(bench, voice) == 0);
    CHECK(bench.clips(voice).empty());

    CHECK(keep(bench) == "Kept what was played: Voice.");
    REQUIRE(bench.clips(voice).size() == 1);
    const TimelineClip& clip = bench.clips(voice).front();
    CHECK(clip.position == bar);
    const std::span<const float> sound = audio(clip).audio->channel(0);
    // On the beat a second later there is what the Song had there.
    const auto at = static_cast<std::size_t>(std::llround(frame_at(clip, bar + 2 * beat)));
    const auto played = std::span(song).subspan(3 * second, second);
    const auto there = place_in(sound, played);
    REQUIRE(there);
    CHECK(std::max(*there, at) - std::min(*there, at) <= 1);

    REQUIRE(in_slot(bench, voice, 0) != nullptr);
    const AudioClip& stood = *in_slot(bench, voice, 0)->audio();
    REQUIRE(stood.audio != nullptr);
    CHECK_FALSE(stood.loop);
    const auto first = place_in(stood.audio->channel(0), after);
    REQUIRE(first);
    CHECK(*first <= second / 100);
    CHECK(stood.audio->frames() <= *first + after.size() + second / 10);

    // One step (REC-39).
    CHECK(bench.session->history().undo_name() == "Keep What Was Played");
    bench.session->editor().undo();
    CHECK(bench.clips(voice).empty());
    CHECK(in_slot(bench, voice, 0) == nullptr);
}

TEST_CASE("What is on the Timeline stays, and what is kept goes into a take row",
          "[app][REC-38]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    const std::vector<float> song = bench.noise(0, 8 * second);
    (void)bench.session->editor().edit("Clip", [&] {
        TimelineClip clip = bench.project().read_audio_clip(bench.folder.path() / "noise.wav",
                                                            false, MediaStorage::copy);
        (void)bench.project().place_clip(voice, std::move(clip), 2 * bar);
    });
    const auto before = bench.clips(voice);
    bench.run(second); // it is remembered from the next poll on
    play(bench, bar, 4 * second); // up to the middle of the clip
    stand(bench, second / 4);
    (void)keep(bench);
    CHECK(bench.clips(voice) == before);
    const Track& track = bench.project().track(voice);
    REQUIRE(track.takes.size() == 1);
    REQUIRE(track.takes.front().size() == 1);
    CHECK(track.takes.front().front().position == bar);
}

TEST_CASE("Notes are kept where they were played, and in a Slot from the first to the last",
          "[app][REC-38]")
{
    Bench bench;
    const TrackId keys = armed_keys(bench);
    bench.engine.transport().locate(0);
    REQUIRE(bench.engine.transport().play());
    const std::uint64_t begun = bench.device->frames_run() + bench.device->output_latency_frames();
    note(bench, begun + 24'000, begun + 36'000, 60);
    bench.run(2 * second);
    stand(bench, second);
    const std::uint64_t now = bench.device->frames_run();
    note(bench, now + 10'000, now + 22'000, 64);
    note(bench, now + 34'000, now + 58'000, 67);
    bench.run(3 * second);

    CHECK(keep(bench) == "Kept what was played: Keys.");
    REQUIRE(bench.clips(keys).size() == 1);
    const TimelineClip& on = bench.clips(keys).front();
    const auto near = [](Tick a, Tick b) { return std::abs(a - b) < beat / 50; };
    REQUIRE(on.clip.midi()->notes.size() == 1);
    CHECK(near(on.position + on.clip.midi()->notes.front().start, beat));
    CHECK(near(on.clip.midi()->notes.front().length, beat / 2));

    REQUIRE(in_slot(bench, keys, 0) != nullptr);
    const MidiClip& stood = *in_slot(bench, keys, 0)->midi();
    REQUIRE(stood.notes.size() == 2);
    CHECK(stood.notes[0].start == 0);
    CHECK(near(stood.notes[1].start, beat));
    CHECK(near(stood.length, 2 * beat));
}

TEST_CASE("What was kept is not kept again, and the memory goes on", "[app][REC-39]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    (void)bench.noise(0, 8 * second);
    play(bench, 0, second);
    stand(bench, second / 4);
    bench.by_hand = phrase(second / 2);
    bench.run(second);
    (void)keep(bench);
    CHECK(clips_in_slots(bench, voice) == 1);
    CHECK(bench.clips(voice).size() == 1);

    CHECK(keep(bench) == "Nothing came in on the armed tracks.");
    CHECK(clips_in_slots(bench, voice) == 1);
    CHECK(bench.clips(voice).size() == 1);

    const std::vector<float> more = phrase(second / 3);
    bench.by_hand = more;
    bench.run(second);
    (void)keep(bench);
    REQUIRE(clips_in_slots(bench, voice) == 2);
    CHECK(place_in(in_slot(bench, voice, 1)->audio()->audio->channel(0), more));
}

TEST_CASE("While everything plays it is kept from where the transport last jumped",
          "[app][REC-38][REC-39]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    (void)bench.noise(0, 10 * second);
    play(bench, 0, second);
    bench.engine.transport().locate(2 * bar);
    bench.run(2 * second);
    (void)keep(bench);
    CHECK(bench.engine.transport().state().playing);
    REQUIRE(bench.clips(voice).size() == 1);
    const TimelineClip& clip = bench.clips(voice).front();
    CHECK(clip.position == 2 * bar);
    CHECK(clip.end(bench.project().tempo_map()) > 2 * bar + 3 * beat);
}

TEST_CASE("Keep works beside a recording, which goes on", "[app][REC-39]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    (void)bench.noise(0, 10 * second);
    bench.start();
    bench.run(2 * second);
    (void)keep(bench);
    CHECK(bench.record().state() == State::records);
    bench.run(second);
    const RecordModel::Result result = bench.stop();
    CHECK(result.written);
    CHECK(bench.clips(voice).size() >= 1);
}

TEST_CASE("A memory reaches back as far as it is set, and goes with the arming",
          "[app][REC-38][REC-39]")
{
    Bench bench;
    KeptModel& model = kept(bench);
    CHECK(model.minutes() == 5);
    CHECK_FALSE(model.remembers());
    CHECK(model.bytes(5) == 5 * 23'040'000);
    const TrackId voice = bench.armed("Voice", "Mic");
    bench.run(256);
    CHECK(model.remembers());
    CHECK(model.bytes(5) == 5 * 11'520'000); // in mono

    SECTION("disarming empties it")
    {
        bench.by_hand = phrase(second / 2);
        bench.run(second);
        bench.engine.recorder().arm(voice, false);
        bench.run(256);
        CHECK_FALSE(model.remembers());
        CHECK(keep(bench) == "Arm a track first: what comes in on it is remembered.");
        bench.engine.recorder().arm(voice, true);
        bench.run(second);
        CHECK(keep(bench) == "Nothing came in on the armed tracks.");
        CHECK(clips_in_slots(bench, voice) == 0);
    }
    SECTION("a minute is a minute")
    {
        model.set_minutes(1);
        const std::vector<float> first = phrase(second);
        bench.by_hand = first;
        bench.run(30 * second);
        const std::vector<float> then = phrase(second / 2);
        bench.by_hand = then;
        bench.run(45 * second);
        (void)keep(bench);
        REQUIRE(clips_in_slots(bench, voice) == 1);
        const auto sound = in_slot(bench, voice, 0)->audio()->audio->channel(0);
        CHECK(place_in(sound, then));
        CHECK(sound.size() < second);
    }
    SECTION("none is none")
    {
        model.set_minutes(0);
        CHECK_FALSE(model.remembers());
        bench.by_hand = phrase(second / 2);
        bench.run(second);
        CHECK(keep(bench).find("switched off") != std::string::npos);
        CHECK(clips_in_slots(bench, voice) == 0);
    }
    SECTION("no more than half an hour")
    {
        model.set_minutes(100);
        CHECK(model.minutes() == 30);
    }
}

TEST_CASE("Lock holds what is kept back from the Timeline, not from a Slot", "[app][UI-154]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    (void)bench.noise(0, 8 * second);
    play(bench, 0, second);
    stand(bench, second / 4);
    bench.by_hand = phrase(second / 2);
    bench.run(second);
    int held = 0;
    bench.session->edit_lock().on_held_back = [&] { ++held; };
    bench.session->edit_lock().set(true);
    (void)keep(bench);
    CHECK(held == 1);
    CHECK(bench.clips(voice).empty());
    CHECK(clips_in_slots(bench, voice) == 1);
    bench.session->edit_lock().set(false);
}

TEST_CASE("Each round of the loop range is kept", "[app][REC-38]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    (void)bench.noise(0, 8 * second);
    (void)bench.session->editor().edit("Loop", [&] {
        bench.project().set_loop_range({.start = 0, .end = bar});
        bench.project().set_loops(true);
    });
    play(bench, 0, 5 * second); // two rounds and a half
    stand(bench, second / 4);
    (void)keep(bench);
    const Track& track = bench.project().track(voice);
    CHECK_FALSE(track.timeline.empty());
    CHECK(track.takes.size() >= 2);
}
