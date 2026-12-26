// SPDX-License-Identifier: AGPL-3.0-or-later

// What comes in, recorded into the Timeline (REC-10, REC-12 to REC-18, REC-27, REC-32 to
// REC-37, TRK-39): through a loopback, so that what is played comes back and has to lie where
// it was.

#include "recording_bench.hpp"

#include <evenflow/engine/takes.hpp>

#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::test;

TEST_CASE("What is played to a click lies on its beats, at every buffer size",
          "[app][REC-10][REC-12][REC-14][REC-17][TEST-18]")
{
    const std::uint32_t buffer = GENERATE(16u, 128u, 441u, 4096u);
    const bool told = GENERATE(true, false);
    CAPTURE(buffer, told);
    // What the device tells of, or what it hides and the user measured.
    const LoopbackDevice::Latency latency =
        told ? LoopbackDevice::Latency{.input = 2'500, .output = 3'100, .hidden = 0}
             : LoopbackDevice::Latency{.input = 1'000, .output = 3'900, .hidden = 700};
    Bench bench(buffer, latency, told ? 0 : 700);
    bench.project().set_tempo(Tempo::from_bpm(GENERATE(120.0, 97.31)));
    bench.clicks(beat, 6);
    const std::vector tracks{bench.armed("One", "Mic"), bench.armed("Two", "Mic"),
                             bench.armed("Three", "Both")};
    bench.start();
    bench.run(3 * second);
    const RecordModel::Result result = bench.stop();
    CHECK(result.written);
    CHECK_FALSE(result.by_itself);
    CHECK(result.message.starts_with("Recorded into the Timeline: One, Two, Three, 0:0"));
    for (const TrackId track : tracks) {
        REQUIRE(bench.clips(track).size() == 1);
        const TimelineClip& clip = bench.clips(track).front();
        CHECK(clip.position == 0);
        const AudioClip& of = audio(clip);
        CHECK(of.anchors.size() == 2); // the tempo stayed
        CHECK(of.source_tempo == bench.project().tempo());
        CHECK(of.audio->channel_count() == (track == tracks.back() ? 2 : 1));
        const auto found = clicks_in(of.audio->channel(0));
        REQUIRE(found.size() >= 4);
        for (std::size_t n = 0; n < found.size(); ++n) {
            const double at = frame_at(clip, beat + static_cast<Tick>(n) * beat);
            CHECK(std::abs(at - static_cast<double>(found[n])) <= 1.0);
        }
    }
}

TEST_CASE("A sound placed as heard lies later by as much as it was heard later",
          "[app][REC-13]")
{
    // Only while the track lets it be heard.
    const bool heard = GENERATE(true, false);
    CAPTURE(heard);
    Bench bench(128, {.input = 2'500, .output = 3'100, .hidden = 0}, 0);
    bench.clicks(beat, 6);
    const TrackId track = bench.armed("One", "Mic");
    (void)bench.session->editor().edit("Place", [&] {
        bench.project().set_placed_as_heard(track, true);
        // The outputs go back into the input here.
        bench.project().set_track_volume(track, -60.0);
        bench.project().set_input_monitor(track,
                                          heard ? InputMonitor::automatic : InputMonitor::off);
    });
    bench.start();
    bench.run(3 * second);
    CHECK(bench.stop().written);
    REQUIRE(bench.clips(track).size() == 1);
    const TimelineClip& clip = bench.clips(track).front();
    const auto found = clicks_in(audio(clip).audio->channel(0));
    REQUIRE(found.size() >= 4);
    for (std::size_t n = 0; n < found.size(); ++n) {
        const double at = frame_at(clip, beat + static_cast<Tick>(n) * beat);
        CHECK(std::abs(static_cast<double>(found[n]) - at - (heard ? 5'600.0 : 0.0)) <= 1.0);
    }
}

TEST_CASE("A recording plays its samples as they came in, and is one undo step",
          "[app][REC-14][REC-26][REC-35][AUD-32]")
{
    Bench bench;
    bench.project().set_tempo(Tempo::from_bpm(GENERATE(120.0, 133.37)));
    const std::vector<float> sound = bench.noise(0, second);
    const TrackId track = bench.armed("Voice", "Mic");
    const std::size_t steps = bench.session->history().position();
    bench.start();
    bench.run(second + 9'600);
    (void)bench.stop();
    CHECK(bench.session->history().position() == steps + 1);
    REQUIRE(bench.clips(track).size() == 1);
    CHECK(audio(bench.clips(track).front()).name == "Voice 1");
    CHECK(audio(bench.clips(track).front()).file == std::filesystem::path("media/Voice 1.wav"));

    REQUIRE(bench.session->undo());
    CHECK(bench.clips(track).empty());
    CHECK(std::filesystem::exists(bench.project().folder() / "media" / "Voice 1.wav"));
    REQUIRE(bench.session->redo());
    CHECK(bench.clips(track).size() == 1);

    // Only one of the two is heard, from the start.
    const auto played = [&](TrackId heard) {
        (void)bench.session->editor().edit("Mute", [&] {
            bench.project().set_track_mute(bench.song, heard != bench.song);
            bench.project().set_track_mute(track, heard != track);
        });
        bench.engine.transport().locate(0);
        bench.run(4'096);
        const auto from = static_cast<std::ptrdiff_t>(bench.sent.size());
        REQUIRE(bench.engine.transport().play());
        bench.run(second);
        bench.engine.transport().stop();
        bench.run(4'096);
        return std::vector<float>(bench.sent.begin() + from, bench.sent.begin() + from + 40'000);
    };
    const std::vector<float> before = played(bench.song);
    const std::vector<float> after = played(track);
    // The clip begins with a short fade (AUD-44), after which it is the same to the last bit.
    CHECK(std::equal(after.begin() + 2'000, after.end(), before.begin() + 2'000));
    CHECK(std::ranges::any_of(before, [](float sample) { return sample != 0.0f; }));
    // As are the samples in the file.
    const auto recorded = audio(bench.clips(track).front()).audio->channel(0);
    const auto begins = static_cast<std::ptrdiff_t>(
        std::llround(frame_at(bench.clips(track).front(), 0)));
    CHECK(std::equal(sound.begin(), sound.end(), recorded.begin() + begins));
}

TEST_CASE("What is recorded follows a tempo that changes", "[app][REC-14]")
{
    Bench bench;
    bench.project().set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                                       {.tick = 2 * beat, .tempo = Tempo::from_bpm(90.0)},
                                       {.tick = 4 * beat, .tempo = Tempo::from_bpm(90.0), .ramps = true},
                                       {.tick = 8 * beat, .tempo = Tempo::from_bpm(150.0)}});
    bench.clicks(0, 12);
    const TrackId track = bench.armed("Drums", "Mic");
    bench.start();
    bench.run(6 * second);
    (void)bench.stop();
    REQUIRE(bench.clips(track).size() == 1);
    const TimelineClip& clip = bench.clips(track).front();
    const auto found = clicks_in(audio(clip).audio->channel(0));
    REQUIRE(found.size() >= 11);
    for (std::size_t n = 0; n < found.size(); ++n) {
        const double at = frame_at(clip, static_cast<Tick>(n) * beat);
        CAPTURE(n, at);
        CHECK(std::abs(at - static_cast<double>(found[n])) <= 1.0);
    }
    CHECK(audio(clip).anchors.size() >= 7);
}

TEST_CASE("Record begins and ends where it is pressed, and Play may follow at once",
          "[app][REC-16][REC-17]")
{
    Bench bench(128, {.input = 6'000, .output = 6'000});
    bench.clicks(beat, 20);
    const TrackId track = bench.armed("Bass", "Mic");
    REQUIRE(bench.engine.transport().play());
    bench.run(second);
    bench.record().toggle();
    bench.run(2 * second);
    CHECK(bench.engine.recorder().state().now);
    bench.record().toggle();
    CHECK(bench.record().state() == State::off);
    bench.run(2'048);
    CHECK(bench.engine.transport().state().playing);
    // The next one begins while the rest of the first comes in.
    bench.record().toggle();
    bench.run(2 * second);
    bench.record().toggle();
    bench.run_until([&] { return bench.clips(track).size() == 2; });
    for (const TimelineClip& clip : bench.clips(track)) {
        auto found = clicks_in(audio(clip).audio->channel(0));
        // What came in at first was played before the clip begins.
        std::erase_if(found, [&](std::size_t frame) {
            return static_cast<double>(frame) < frame_at(clip, clip.position) - 1.0;
        });
        CHECK(found.size() >= 3);
        const Tick first = (clip.position + beat - 1) / beat * beat;
        for (std::size_t n = 0; n < found.size(); ++n) {
            const double at = frame_at(clip, first + static_cast<Tick>(n) * beat);
            CHECK(std::abs(at - static_cast<double>(found[n])) <= 1.0);
        }
    }
    CHECK(audio(bench.clips(track)[1]).name == "Bass 2");
}

TEST_CASE("A track armed or disarmed meanwhile is recorded from or up to then",
          "[app][REC-10][REC-18]")
{
    Bench bench;
    bench.clicks(0, 40);
    const TrackId first = bench.armed("First", "Mic");
    bench.start();
    bench.run(second);
    const TrackId second_track = bench.armed("Second", "Mic");
    bench.run(second);
    bench.engine.recorder().arm(first, false);
    bench.run(second);
    // Moving ends the clips and begins new ones, in the same file.
    bench.engine.transport().locate(16 * beat);
    bench.run(second);
    (void)bench.stop();
    REQUIRE(bench.clips(first).size() == 1);
    CHECK(std::abs(bench.clips(first).front().end(bench.project().tempo_map()) - 4 * beat)
          < beat / 4);
    REQUIRE(bench.clips(second_track).size() == 2);
    const auto& clips = bench.clips(second_track);
    CHECK(std::abs(clips[0].position - 2 * beat) < beat / 4);
    CHECK(clips[1].position == 16 * beat);
    CHECK(audio(clips[0]).file == audio(clips[1]).file);
    for (const TimelineClip& clip : clips) {
        const Tick on = (clip.position + beat - 1) / beat * beat;
        const auto at = static_cast<std::ptrdiff_t>(std::llround(frame_at(clip, on)));
        const auto sound = audio(clip).audio->channel(0);
        CHECK(clicks_in(sound.subspan(static_cast<std::size_t>(std::max<std::ptrdiff_t>(at - 1, 0)), 3))
                  .size()
              == 1);
    }
}

TEST_CASE("What another track plays is recorded where that track has it",
          "[app][REC-12][TRK-39]")
{
    const bool both = GENERATE(false, true);
    CAPTURE(both);
    Bench bench(256, {.input = 300, .output = 400});
    const std::vector<float> sound = bench.noise(beat, second);
    TrackId taker{};
    (void)bench.session->editor().edit("Take", [&] {
        taker = bench.project().add_audio_track("Mix");
        if (both) {
            bench.project().set_hardware_input(taker, "Line"); // on which nothing comes
            bench.project().set_track_output(bench.song, AudioOutput::to_track(taker));
        } else {
            bench.project().set_track_input(taker, bench.song, TapPoint::before_effects);
        }
        bench.project().set_track_mute(taker, true); // which is not in it
        bench.project().set_track_volume(taker, -20.0);
    });
    bench.run(256);
    bench.engine.recorder().arm(taker, true);
    bench.start();
    bench.run(2 * second);
    CAPTURE(bench.stop().message, bench.project().track(taker).takes.size());
    REQUIRE(bench.clips(taker).size() == 1);
    const TimelineClip& clip = bench.clips(taker).front();
    const auto from = static_cast<std::size_t>(std::llround(frame_at(clip, beat)));
    const auto recorded = audio(clip).audio->channel(0);
    REQUIRE(recorded.size() > from + second);
    CHECK(std::equal(sound.begin(), sound.end(),
                     recorded.begin() + static_cast<std::ptrdiff_t>(from)));
}

TEST_CASE("The track's own clips rest while it is recorded, and give way",
          "[app][REC-15][TAKE-1][TAKE-4]")
{
    Bench bench;
    const TrackId track = bench.armed("Keys", "Line"); // on which nothing comes
    (void)bench.session->editor().edit("Old", [&] {
        const std::filesystem::path file = bench.folder.path() / "old.wav";
        evenflow::test::write_file(
            file, evenflow::test::float_wav_file(48'000, {std::vector<float>(4 * second, 0.25f)}));
        (void)bench.project().place_clip(
            track, bench.project().read_audio_clip(file, false, MediaStorage::copy), 0);
    });
    bench.run(256);
    bench.start();
    bench.sent.clear();
    bench.run(second);
    CHECK(std::ranges::all_of(std::span(bench.sent).subspan(second / 2),
                              [](float sample) { return sample == 0.0f; }));
    (void)bench.stop();
    REQUIRE(bench.clips(track).size() == 2);
    CHECK(audio(bench.clips(track)[0]).name == "Keys 1");
    CHECK(audio(bench.clips(track)[1]).name == "old");
    CHECK(bench.clips(track)[1].position
          == bench.clips(track)[0].end(bench.project().tempo_map()));

    // Both are takes: what gave way, for as long as it did, and over it what was recorded.
    const auto names = [&] {
        std::vector<std::vector<std::string>> rows;
        for (const auto& row : bench.project().track(track).takes) {
            auto& there = rows.emplace_back();
            for (const TimelineClip& take : row) {
                there.push_back(take.clip->name);
            }
        }
        return rows;
    };
    CHECK(names() == std::vector<std::vector<std::string>>{{"old"}, {"Keys 1"}});
    const auto& takes = bench.project().track(track).takes;
    CHECK(takes[0][0].position == 0);
    CHECK(std::abs(takes[0][0].end(bench.project().tempo_map()) - bench.clips(track)[1].position) <= 4);
    const TimelineClip& recorded = takes[1][0];
    CHECK(recorded.position == 0);
    CHECK(audio(recorded).audio == audio(bench.clips(track)[0]).audio);
    CHECK(parts_in_use(bench.project().track(track), recorded, bench.project().tempo_map()).size() == 1);

    // Once more: the take that gives way is there already, and "old" has more to give.
    bench.start();
    bench.run(2 * second);
    (void)bench.stop();
    CHECK(names()
          == std::vector<std::vector<std::string>>{{"old"}, {"Keys 1", "old"}, {"Keys 2"}});
    CHECK(bench.session->undo());
    CHECK(names().size() == 2);
}

TEST_CASE("The performance and what comes in are one recording", "[app][REC-10][REC-35]")
{
    Bench bench;
    TrackId keys{};
    ClipId clip{};
    (void)bench.session->editor().edit("Keys", [&] {
        keys = bench.project().add_midi_track("Keys");
        clip = bench.project().create_midi_clip(keys, 0).id;
        bench.project().set_launch_quantization(LaunchQuantization::none());
    });
    const TrackId track = bench.armed("Voice", "Mic");
    bench.start();
    REQUIRE(bench.engine.launch_clip(keys, clip));
    const std::size_t steps = bench.session->history().position();
    bench.run(second);
    const RecordModel::Result result = bench.stop();
    CHECK(result.message.starts_with("Recorded into the Timeline: Keys, Voice, 0:01"));
    CHECK(bench.session->history().position() == steps + 1);
    CHECK(bench.clips(keys).size() == 1);
    CHECK(bench.clips(track).size() == 1);
    CHECK(bench.session->undo());
    CHECK(bench.clips(keys).empty());
    CHECK(bench.clips(track).empty());
}

TEST_CASE("A file has the track's name and a number that is free", "[app][REC-27]")
{
    Bench bench;
    std::filesystem::create_directories(bench.project().folder() / "media");
    evenflow::test::write_file(bench.project().folder() / "media" / "Gtr LR 1.wav",
                               evenflow::test::Bytes{1});
    const TrackId track = bench.armed("Gtr: L/R", "Mic");
    const TrackId odd = bench.armed("???", "Mic");
    bench.start();
    bench.run(second / 2);
    (void)bench.session->editor().edit("Rename", [&] {
        bench.project().rename_track(track, "Guitar");
    });
    (void)bench.stop();
    REQUIRE(bench.clips(track).size() == 1);
    CHECK(audio(bench.clips(track).front()).file == std::filesystem::path("media/Gtr LR 2.wav"));
    CHECK(audio(bench.clips(odd).front()).file == std::filesystem::path("media/Recording 1.wav"));
}

TEST_CASE("After a dropout the recording lies where it was, with a mark there", "[app][REC-32]")
{
    Bench bench;
    bench.clicks(beat, 10);
    const TrackId track = bench.armed("Voice", "Mic");
    bench.start();
    bench.run(second);
    bench.engine.performance().report_xrun();
    bench.run(2 * second);
    const RecordModel::Result result = bench.stop();
    CHECK(result.message.find("The audio device lost some of it at 1.3.") != std::string::npos);
    REQUIRE(bench.clips(track).size() == 1);
    const AudioClip& clip = audio(bench.clips(track).front());
    REQUIRE(clip.gaps.size() == 1);
    CHECK(std::abs(static_cast<double>(clip.gaps.front().frame) - 48'256.0) < 512.0);
    const auto found = clicks_in(clip.audio->channel(0));
    REQUIRE(found.size() >= 5);
    for (std::size_t n = 0; n < found.size(); ++n) {
        CHECK(std::abs(frame_at(bench.clips(track).front(), static_cast<Tick>(n + 1) * beat)
                       - static_cast<double>(found[n]))
              <= 1.0);
    }
    // The mark is kept with the Project.
    bench.session->save_as(bench.folder.path() / "saved");
    const Project again = open_project(bench.folder.path() / "saved");
    CHECK(again.track(track).timeline.front().clip.audio()->gaps == clip.gaps);
}

TEST_CASE("A device that goes away or is opened anew ends the recording, which is kept",
          "[app][REC-33][REC-37][scenario-51]")
{
    Bench bench;
    bench.clicks(beat, 10);
    const TrackId track = bench.armed("Voice", "Mic");
    bench.start();
    bench.run(second);
    const bool again = GENERATE(false, true);
    CAPTURE(again);
    bench.device->stop();
    if (again) {
        bench.open(512);
    }
    std::optional<RecordModel::Result> result;
    for (int n = 0; n < 1'000 && !result; ++n) {
        bench.record().poll();
        result = bench.record().take_result();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    REQUIRE(result);
    CHECK(result->by_itself);
    CHECK(result->written);
    CHECK(result->message.starts_with("Recording ended: the audio device went away"));
    CHECK(bench.record().state() == State::off);
    REQUIRE(bench.clips(track).size() == 1);
    const auto found = clicks_in(audio(bench.clips(track).front()).audio->channel(0));
    REQUIRE_FALSE(found.empty());
    CHECK(std::abs(frame_at(bench.clips(track).front(), beat) - static_cast<double>(found[0]))
          <= 1.0);
    if (!again) {
        bench.open(128);
    }
    bench.start(); // another can follow
    bench.run(second / 2);
    CHECK(bench.stop().written);
}

TEST_CASE("Other work goes on while a track is recorded", "[app][REC-36]")
{
    Bench bench;
    const TrackId track = bench.armed("Voice", "Mic");
    bench.session->save_as(bench.folder.path() / "saved");
    bench.run(256);
    bench.engine.recorder().arm(track, true);
    bench.start();
    bench.run(second);

    // It cannot be deleted, by itself or with others.
    auto& grid = bench.session->grid();
    const std::size_t tracks = bench.project().tracks().size();
    CHECK(grid.remove_tracks({bench.song, track})
          == "Voice is being recorded: it cannot be deleted.");
    CHECK(bench.project().tracks().size() == tracks);
    // Undo takes back the edit before.
    (void)bench.session->editor().edit("Rename", [&] {
        bench.project().rename_track(track, "Singer");
    });
    CHECK(bench.session->undo());
    CHECK(bench.record().state() == State::records);

    // Save has what there is so far.
    bench.run_until([&] {
        const auto so_far = bench.record().project_so_far();
        return so_far && !so_far->track(track).timeline.empty();
    });
    bench.session->save();
    const Project saved = open_project(bench.project().folder());
    REQUIRE(saved.track(track).timeline.size() == 1);
    CHECK(saved.track(track).timeline.front().clip.audio()->audio != nullptr);
    CHECK(bench.clips(track).empty());

    // Another input ends it, and keeps it; and does not begin another.
    (void)bench.session->editor().edit("Input", [&] {
        bench.project().set_hardware_input(track, "Line");
    });
    bench.run(second);
    CHECK_FALSE(bench.engine.recorder().records_sound(track));
    CHECK(grid.why_tracks_stay({track}).empty());
    CHECK(bench.stop().written);
    REQUIRE(bench.clips(track).size() == 1);
    CHECK(bench.clips(track).front().end(bench.project().tempo_map()) < 4 * beat);
}

TEST_CASE("What goes before the Project ends the recording, with all of it", "[app][REC-36]")
{
    Bench bench(128, {.input = 2'000, .output = 2'000});
    bench.clicks(0, 10);
    const TrackId track = bench.armed("Voice", "Mic");
    bench.start();
    bench.run(second);
    // The audio goes on meanwhile, on its own thread.
    std::atomic<bool> over{false};
    std::thread audio_thread([&] {
        while (!over) {
            bench.device->step(128);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    bench.record().finish();
    over = true;
    audio_thread.join();
    REQUIRE(bench.clips(track).size() == 1);
    CHECK(clicks_in(audio(bench.clips(track).front()).audio->channel(0)).size() >= 2);
    CHECK(bench.record().state() == State::off);
}

TEST_CASE("A track with the Grid keeps the clips it plays, and what comes in as a take",
          "[app][REC-11]")
{
    Bench bench;
    const TrackId track = bench.armed("Loop", "Mic");
    ClipId clip{};
    (void)bench.session->editor().edit("Slot", [&] {
        const std::filesystem::path file = bench.folder.path() / "loop.wav";
        evenflow::test::write_file(
            file, evenflow::test::float_wav_file(48'000, {std::vector<float>(second, 0.1f)}));
        clip = bench.project().import_audio_clip(track, 0, file, false).id;
        bench.project().set_launch_quantization(LaunchQuantization::none());
    });
    bench.start();
    bench.run(second);
    REQUIRE(bench.engine.launch_clip(track, clip));
    bench.run(second / 2);
    (void)bench.stop();
    REQUIRE(bench.clips(track).size() == 2);
    CHECK(audio(bench.clips(track)[0]).name == "Loop 1");
    CHECK(audio(bench.clips(track)[1]).name == "loop");
    // All that came in, first beside the Timeline's clips and then beside the Grid's.
    const auto& takes = bench.project().track(track).takes;
    REQUIRE(takes.size() == 1);
    REQUIRE(takes[0].size() == 2);
    CHECK(takes[0][0].position == bench.clips(track)[0].position);
    CHECK(takes[0][1].clip->name == "Loop 1");
    CHECK(takes[0][1].position == bench.clips(track)[1].position);
    CHECK(audio(takes[0][1]).audio == audio(bench.clips(track)[0]).audio);
    CHECK(std::abs(frame_at(takes[0][1], takes[0][1].position)
                   - frame_at(takes[0][0], takes[0][0].end(bench.project().tempo_map())))
          <= 1.0);
    CHECK(bench.engine.playback(track).with_grid);
}

TEST_CASE("A Project that is closed while it is recorded leaves the recorder its disk",
          "[app][REC-29]")
{
    Bench bench;
    auto disk = std::make_shared<FileSystemDisk>();
    const std::weak_ptr<FileSystemDisk> there = disk;
    bench.record().set_disk(std::move(disk));
    (void)bench.armed("Vox", "Mic");
    bench.start();
    bench.run(second / 4);
    REQUIRE(bench.record().state() == RecordModel::State::records);
    // The engine still has the sound, and so the recorder, whose thread writes on.
    bench.session.reset();
    CHECK_FALSE(there.expired());
}
