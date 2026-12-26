// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording into the Slots of the Grid (GRID-72 to GRID-79).

#include "recording_bench.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/recorder_disk.hpp>
#include <evenflow/engine/slot_recording.hpp>
#include <evenflow/engine/sound_recorder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

using namespace evenflow::test;

namespace {

constexpr Tick bar = 4 * beat;

// The engine alone, before anything of the app looks after it.
struct Slots {
    explicit Slots(Bench& of) : bench(of) {}
    Bench& bench;
    // The engine may have the recorder for longer than this lasts, and it goes on writing.
    std::shared_ptr<FileSystemDisk> disk = std::make_shared<FileSystemDisk>();
    std::shared_ptr<SoundRecorder> recorder{
        new SoundRecorder(*disk, 48'000),
        [disk = disk](SoundRecorder* gone) { delete gone; }};

    std::shared_ptr<SlotRecording> record(TrackId track, Tick length = 0,
                                          std::uint64_t round_trip = 0)
    {
        const auto sound = recorder->begin(bench.folder.path() / "slot.wav", 1);
        REQUIRE(sound);
        const std::vector<Recorder::IntoSlot> into{{.track = track,
                                                  .clip = bench.project().reserve_clip_id(),
                                                  .length = length,
                                                  .recorder = recorder,
                                                  .sound = sound,
                                                  .round_trip = round_trip}};
        const auto begun = bench.engine.recorder().record_into_slots(into);
        REQUIRE(begun.size() == 1);
        return begun.front();
    }
};

} // namespace

TEST_CASE("A recording into a Slot plays on the sample on which it ends, as it came in",
          "[app][GRID-72][GRID-73][GRID-74]")
{
    const std::uint32_t buffer = GENERATE(64U, 512U);
    const LoopbackDevice::Latency latency{.input = buffer, .output = buffer, .hidden = 0};
    CAPTURE(buffer);
    Bench bench(buffer, latency);
    const TrackId voice = bench.armed("Voice", "Mic");
    const std::vector<float> noise = bench.noise(0, 5 * 2 * second); // five bars at 120 BPM
    Slots slots(bench);
    REQUIRE(bench.engine.transport().play());
    bench.run(second); // half a bar
    const auto recording =
        slots.record(voice, bar, bench.device->input_latency_frames()
                                     + bench.device->output_latency_frames());
    bench.run(256);
    CHECK(recording->state() == SlotRecording::State::waits);
    bench.run(second);
    CHECK(recording->state() == SlotRecording::State::records);
    bench.run(2 * second);
    CHECK(recording->state() == SlotRecording::State::ended);
    CHECK(recording->length() == bar);
    CHECK(recording->until_frame() - recording->from_frame() == 2 * second);

    // The Song rests from then on: what sounds is the clip, over and over.
    bench.run(4 * second);
    const std::size_t began = static_cast<std::size_t>(recording->from_frame());
    const std::span<const float> sent = bench.sent;
    const auto second_bar = std::span(noise).subspan(2 * second, 2 * second);
    REQUIRE(sent.size() > began + 6 * second);
    for (std::size_t n = 0; n < 2 * second; n += 97) {
        // Beside the Song, which has other bars there.
        const float song = noise[4 * second + n];
        CAPTURE(n);
        REQUIRE(std::abs(sent[began + 2 * second + n] - song - second_bar[n]) < 1e-3F);
    }
}

namespace {

const AudioClip& audio_in(Bench& bench, TrackId track, std::size_t scene)
{
    const Slot& slot = bench.project().track(track).slots.at(scene);
    REQUIRE(slot.clip.audio() != nullptr);
    REQUIRE(slot.clip.audio()->audio != nullptr);
    return *slot.clip.audio();
}

void wait_written(Bench& bench)
{
    bench.run_until([&] { return !bench.session->slots().busy(); });
}

} // namespace

TEST_CASE("The clip in the Slot takes over from memory without a click, in both Stretch modes",
          "[app][GRID-74][GRID-79]")
{
    const StretchMode mode = GENERATE(StretchMode::high_quality, StretchMode::repitch);
    Bench bench;
    bench.session->set_default_stretch_mode(mode);
    const TrackId voice = bench.armed("Voice", "Line");
    // The second input has nothing: a sine is put there by hand.
    SlotRecorder& slots = bench.session->slots();
    (void)bench.session->editor().edit("Sine", [&] {
        const std::filesystem::path file = bench.folder.path() / "sine.wav";
        std::vector<float> sound(8 * second);
        for (std::size_t n = 0; n < sound.size(); ++n) {
            sound[n] = 0.25F * static_cast<float>(std::sin(static_cast<double>(n) * 0.0261799387799));
        }
        write_file(file, float_wav_file(48'000, {sound}));
        TimelineClip clip = bench.project().read_audio_clip(file, false, MediaStorage::copy);
        clip.clip.audio()->declick = false;
        (void)bench.project().place_clip(bench.song, std::move(clip), 0);
        bench.project().set_hardware_input(voice, "Mic");
    });
    bench.run(256);
    slots.set_bars(1);
    CHECK(slots.can_record(voice, 1));
    REQUIRE(slots.press(voice, 1).empty()); // which starts the transport
    bench.run(second);
    REQUIRE(slots.at(voice, 1).has_value());
    CHECK(slots.at(voice, 1)->state == SlotRecorder::State::records);
    CHECK_FALSE(slots.can_record(voice, 1));
    CHECK(bench.engine.playback(voice).with_grid);
    bench.run(3 * second / 2);
    wait_written(bench);
    const AudioClip& clip = audio_in(bench, voice, 1);
    CHECK(clip.stretch_mode == mode);
    CHECK(clip.loop);
    CHECK(clip.region_end_tick() == bar);
    CHECK(bench.engine.playback(voice).clip == clip.id);
    CHECK_FALSE(clip.launch_quantization.has_value());
    CHECK(clip.launch_mode == LaunchMode::trigger);
    CHECK(clip.name == "Voice 1");
    // Over the Song's sine there is the clip's, of a whole number of periods: no step in it.
    const std::size_t from = bench.sent.size();
    (void)bench.session->editor().edit("Stop the sine", [&] {
        const ClipId song = bench.clips(bench.song).front().id();
        bench.project().remove_clip(song);
    });
    bench.run(4 * second);
    const std::span<const float> sent = bench.sent;
    for (std::size_t n = from + 4'000; n + 1 < sent.size(); ++n) {
        CAPTURE(n - from);
        REQUIRE(std::abs(sent[n + 1] - sent[n]) < 0.01F);
    }
    CHECK(std::ranges::max(sent.subspan(sent.size() - second)) > 0.2F);
    CHECK(bench.session->history().undo_name() == "Stop the sine");
    bench.session->editor().undo();
    CHECK(bench.session->history().undo_name() == "Record Clip");
    bench.session->editor().undo();
    CHECK(bench.project().track(voice).slots[1].empty());
}

TEST_CASE("Open, a recording ends when it is pressed again, or with a launch, a stop or the "
          "transport",
          "[app][GRID-73][GRID-78]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    SlotRecorder& slots = bench.session->slots();
    const int how = GENERATE(0, 1, 2, 3);
    CAPTURE(how);
    REQUIRE(slots.press(voice, 0).empty());
    bench.run(2 * second + second / 2); // into the second bar
    REQUIRE(slots.at(voice, 0)->state == SlotRecorder::State::records);
    CHECK(slots.at(voice, 0)->wanted == 0);
    switch (how) {
    case 0: REQUIRE(slots.press(voice, 0).empty()); break;
    case 1: REQUIRE(slots.press(voice, 3).empty()); break; // another begins there
    case 2: REQUIRE(bench.engine.stop_track(voice)); break;
    default: bench.engine.transport().stop(); break;
    }
    bench.run(second);
    if (how < 3) {
        CHECK(slots.at(voice, 0)->state == SlotRecorder::State::records);
    }
    bench.run(second);
    const std::optional<ClipId> clip = slots.clip_at(voice, 0);
    if (how == 1) {
        CHECK(slots.at(voice, 3)->state == SlotRecorder::State::records);
        CHECK_FALSE(bench.engine.playback(voice).clip.has_value());
        REQUIRE(slots.press(voice, 3).empty());
        bench.run(2 * second);
    }
    wait_written(bench);
    const AudioClip& made = audio_in(bench, voice, 0);
    if (clip) {
        CHECK(made.id == *clip);
    }
    if (how < 3) {
        CHECK(made.region_end_tick() == 2 * bar);
    } else { // within a block
        CHECK(std::abs(made.region_end_tick() - 5 * bar / 4) < beat / 10);
    }
    CHECK(bench.engine.playback(voice).clip.has_value() == (how < 2));
    if (how == 0) {
        CHECK(bench.engine.playback(voice).clip == made.id);
    }
}

TEST_CASE("A recording that waits is called off, and leaves nothing", "[app][GRID-72]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    SlotRecorder& slots = bench.session->slots();
    REQUIRE(bench.engine.transport().play());
    bench.run(second);
    const int how = GENERATE(0, 1, 2);
    REQUIRE(slots.press(voice, 0).empty());
    bench.run(256);
    REQUIRE(slots.at(voice, 0)->state == SlotRecorder::State::waits);
    CHECK(slots.at(voice, 0)->left.has_value());
    switch (how) {
    case 0: REQUIRE(slots.press(voice, 0).empty()); break;
    case 1: REQUIRE(bench.engine.cancel_launches()); break;
    default: bench.engine.transport().stop(); break;
    }
    bench.run(256);
    CHECK_FALSE(slots.at(voice, 0).has_value());
    CHECK_FALSE(slots.busy());
    CHECK(slots.can_record(voice, 0));
    bench.run(2 * second);
    CHECK(bench.project().track(voice).slots[0].empty());
    bench.run_until([&] {
        return !std::filesystem::exists(bench.project().folder() / "media" / "Voice 1.wav");
    });
}

TEST_CASE("Shorter than the round trip, a recording plays one pass later", "[app][GRID-74]")
{
    // 50 ms, and no launch quantization.
    Bench bench(256, {.input = 1'200, .output = 1'200, .hidden = 0});
    (void)bench.session->editor().edit("At once", [&] {
        bench.project().set_launch_quantization(LaunchQuantization::none());
    });
    const TrackId voice = bench.armed("Voice", "Mic");
    const std::vector<float> noise = bench.noise(0, 4 * second);
    SlotRecorder& slots = bench.session->slots();
    REQUIRE(bench.engine.transport().play());
    bench.run(second);
    REQUIRE(slots.press(voice, 0).empty());
    bench.run(256);
    REQUIRE(slots.at(voice, 0)->state == SlotRecorder::State::records);
    const std::size_t frames = GENERATE(1'024U, 1'792U, 4'096U);
    bench.run(frames - 256);
    REQUIRE(slots.press(voice, 0).empty());
    const std::size_t ended = bench.sent.size();
    bench.run(256);
    CHECK(slots.at(voice, 0)->state == SlotRecorder::State::ends);
    const std::size_t behind = 2'400 + 2 * 256 + 8;
    const std::size_t late = (behind - 1) / frames;
    CAPTURE(frames, late);
    bench.run((late + 2) * frames);
    // What was played in it comes back on its place, beside the Song.
    const std::size_t played = ended - frames; // at what the Song played then
    const std::size_t song = static_cast<std::size_t>(
        std::ranges::search(bench.sent, std::span(noise).first(64)).begin() - bench.sent.begin());
    for (std::size_t n = 0; n < frames - 64; n += 13) {
        const std::size_t at = ended + late * frames + n;
        CAPTURE(n);
        if (late > 0) {
            REQUIRE(std::abs(bench.sent[ended + n] - noise[ended + n - song]) < 1e-3F);
        }
        REQUIRE(std::abs(bench.sent[at] - noise[at - song] - noise[played + n - song]) < 2e-3F);
    }
    wait_written(bench);
}

TEST_CASE("Then stop lets the track rest when its recording ends", "[app][GRID-74]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    SlotRecorder& slots = bench.session->slots();
    slots.set_bars(1);
    REQUIRE(slots.press(voice, 0).empty());
    slots.set_then_stops(voice, 0, true);
    bench.run(second);
    CHECK(slots.at(voice, 0)->then_stops);
    bench.run(second + second / 2);
    wait_written(bench);
    CHECK(audio_in(bench, voice, 0).loop);
    CHECK_FALSE(bench.engine.playback(voice).clip.has_value());
    CHECK(bench.engine.playback(voice).with_grid);
}

TEST_CASE("A tempo that changes while a Slot is recorded leaves the clip on the beats",
          "[app][GRID-74][REC-14]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    bench.clicks(0, 8);
    SlotRecorder& slots = bench.session->slots();
    slots.set_bars(2);
    REQUIRE(slots.press(voice, 0).empty());
    bench.run(2 * second);
    bench.session->set_tempo(Tempo::from_bpm(90.0));
    bench.run(3 * second);
    wait_written(bench);
    const AudioClip& clip = audio_in(bench, voice, 0);
    const std::vector<std::size_t> clicks = clicks_in(clip.audio->channel(0));
    REQUIRE(clicks.size() >= 8);
    const AnchorMap map(clip.anchors, 1.0, frames_per_tick(48'000, clip.source_tempo), 48'000);
    for (int n = 0; n < 8; ++n) {
        std::size_t hint = 0;
        CAPTURE(n);
        CHECK(std::abs(map.frame_at(static_cast<double>(n * beat), hint)
                       - static_cast<double>(clicks[static_cast<std::size_t>(n)])) <= 2.0);
    }
    CHECK(clip.anchors.size() == 3);
}

TEST_CASE("Record Scene begins in all armed tracks on one sample, as one undo step",
          "[app][GRID-75][GRID-79]")
{
    Bench bench;
    const TrackId one = bench.armed("One", "Mic");
    const TrackId two = bench.armed("Two", "Both");
    TrackId keys{};
    (void)bench.session->editor().edit("Add Track", [&] {
        keys = bench.project().add_midi_track("Keys");
    });
    bench.run(256);
    bench.engine.recorder().arm(keys, true);
    SlotRecorder& slots = bench.session->slots();
    CHECK(slots.can_record_scene(2));
    REQUIRE(slots.press_scene(2).empty());
    bench.run(second);
    CHECK(slots.in_scene(2));
    CHECK_FALSE(slots.in_scene(1));
    REQUIRE(slots.press_scene(2).empty());
    bench.run(second + second / 2);
    wait_written(bench);
    CHECK(bench.session->history().undo_name() == "Record Scene");
    CHECK(audio_in(bench, one, 2).region_end_tick() == bar);
    CHECK(audio_in(bench, two, 2).audio->channel_count() == 2);
    CHECK(audio_in(bench, one, 2).audio->frames() == audio_in(bench, two, 2).audio->frames());
    REQUIRE(bench.project().track(keys).slots[2].clip.midi() != nullptr);
    CHECK(bench.project().track(keys).slots[2].clip.midi()->length == bar);
    bench.session->editor().undo();
    for (const TrackId track : {one, two, keys}) {
        CHECK(bench.project().track(track).slots[2].empty());
    }

    // Launching the Scene records nothing: its stop marks do what they say.
    REQUIRE(bench.engine.launch_scene(bench.project().scenes()[2].id));
    bench.run(3 * second);
    CHECK_FALSE(slots.busy());
}

TEST_CASE("A command records below the last clip, and makes a Scene if there is no room",
          "[app][GRID-77]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    SlotRecorder& slots = bench.session->slots();
    const std::size_t scenes = bench.project().scenes().size();
    CHECK(slots.record_below({&bench.song, 1}) == "Select a track that is armed first.");
    slots.set_bars(1);
    REQUIRE(slots.record_below({&voice, 1}).empty());
    bench.run(256);
    CHECK(slots.at(voice, 0).has_value());
    bench.run(3 * second);
    wait_written(bench);
    (void)bench.session->editor().edit("Copy", [&] {
        const TimelineClip copy = bench.project().as_on_timeline(audio_in(bench, voice, 0).id);
        (void)bench.project().put_in_slot(voice, scenes - 1, copy);
    });
    REQUIRE(slots.record_below({&voice, 1}).empty());
    CHECK(bench.project().scenes().size() == scenes + 1);
    bench.run(5 * second);
    wait_written(bench);
    CHECK(audio_in(bench, voice, scenes).name == "Voice 2");
}

TEST_CASE("With Record on, the clip is in the Timeline too, with the same file",
          "[app][GRID-79][REC-2]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    bench.clicks(0, 16);
    SlotRecorder& slots = bench.session->slots();
    slots.set_bars(1);
    bench.record().toggle();
    REQUIRE(slots.press(voice, 0).empty());
    bench.run(6 * second);
    wait_written(bench);
    (void)bench.stop();
    CHECK(bench.engine.playback(voice).with_grid);
    const std::filesystem::path file = audio_in(bench, voice, 0).file;
    const auto& there = bench.clips(voice);
    REQUIRE_FALSE(there.empty());
    CHECK(there.front().position == bar);
    CHECK(audio(there.front()).file == file);
    CHECK(frame_at(there.front(), bar + beat)
          == Catch::Approx(static_cast<double>(clicks_in(audio(there.front()).audio->channel(0))[1]))
                 .margin(1.0));
}

TEST_CASE("Notes recorded into a Slot are heard in its next pass, and are its clip's",
          "[app][GRID-74][GRID-79][REC-23][REC-24]")
{
    Bench bench;
    TrackId keys{};
    set_midi_inputs(bench.engine, {{.name = "Keyboard"}});
    set_midi_outputs(bench.engine, {{.name = "Out"}});
    (void)bench.session->editor().edit("Keys", [&] {
        keys = bench.project().add_midi_track("Keys");
        bench.project().set_track_midi_input(keys, MidiInputSource{.port = "Keyboard"});
        bench.project().set_track_midi_output(keys, MidiOutputTarget{.port = "Out", .channel = 1});
    });
    bench.run(256);
    bench.engine.recorder().arm(keys, true);
    SlotRecorder& slots = bench.session->slots();
    slots.set_bars(1);
    REQUIRE(slots.press(keys, 0).empty());
    const std::uint64_t begun = bench.device->frames_run();
    const auto play = [&](double beats, MidiMessage message) {
        bench.device->send_midi(0,
                                begun + bench.device->output_latency_frames()
                                    + static_cast<std::uint64_t>(beats * 24'000.0),
                                message);
    };
    play(1.0, MidiMessage::note_on(0, 60, 90));
    play(1.5, MidiMessage::note_off(0, 60));
    play(3.5, MidiMessage::note_on(0, 64, 80)); // held over the end
    play(4.5, MidiMessage::note_off(0, 64));
    bench.run(4 * second);
    wait_written(bench);
    const Slot& slot = bench.project().track(keys).slots[0];
    REQUIRE(slot.clip.midi() != nullptr);
    const MidiClip& clip = *slot.clip.midi();
    CHECK(clip.name == "Keys 1");
    CHECK(clip.length == bar);
    CHECK(clip.loop);
    REQUIRE(clip.notes.size() == 2);
    const Tick near = beat / 100;
    CHECK(std::abs(clip.notes[0].start - beat) < near);
    CHECK(std::abs(clip.notes[0].length - beat / 2) < near);
    CHECK(clip.notes[0].velocity == 90);
    CHECK(std::abs(clip.notes[1].start - 7 * beat / 2) < near);
    CHECK(clip.notes[1].start + clip.notes[1].length == bar);
    // Heard live, and again a bar later, whether the document had the clip by then or not.
    std::vector<double> heard;
    for (const LoopbackDevice::MidiRecord& event : bench.device->midi_events(0)) {
        if (event.message.is_note_on() && event.message.data1 == 60) {
            heard.push_back((static_cast<double>(event.frame) - static_cast<double>(begun))
                            / 24'000.0);
        }
    }
    CHECK(std::ranges::count_if(heard, [](double at) { return std::abs(at - 5.0) < 0.02; }) == 1);
}

TEST_CASE("The Grid says what a Slot records, and keeps its place", "[app][GRID-72][GRID-78][UI-144][UI-153]")
{
    using Record = GridModel::SlotView::Record;
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    GridModel& grid = bench.session->grid();
    SlotRecorder& slots = bench.session->slots();
    const std::size_t track = *grid.track_position(voice);
    const std::size_t song = *grid.track_position(bench.song);
    CHECK(grid.slot(track, 0).record == Record::can);
    CHECK_FALSE(grid.slot(track, 0).stop_mark);
    CHECK(grid.has_stop_mark(track, 0));
    CHECK(grid.slot(song, 0).record == Record::no);
    CHECK(grid.slot(song, 0).stop_mark);
    slots.set_bars(8);
    REQUIRE(bench.engine.transport().play());
    bench.run(second);
    grid.select_slot(track, 0);
    REQUIRE(grid.can_launch_selection());
    REQUIRE(grid.press_launch_selection()); // Return
    bench.run(256);
    CHECK(grid.slot(track, 0).record == Record::waits);
    CHECK(grid.slot(track, 0).record_words == "0.2.0");
    REQUIRE(grid.next_change().has_value());
    CHECK(grid.next_change()->what == "records");
    CHECK(grid.next_change()->track == track);
    REQUIRE(grid.waiting_action(track).has_value());
    CHECK(grid.waiting_action(track)->coming == "records");
    CHECK(grid.waiting_action(track)->left == "0.2.0");
    bench.run(6 * second);
    const GridModel::SlotView now = grid.slot(track, 0);
    CHECK(now.record == Record::records);
    CHECK(now.record_words == "3 of 8");
    CHECK(now.record_more == "5 left");
    REQUIRE(now.record_part.has_value());
    CHECK(std::abs(*now.record_part - 2.5 / 8.0) < 0.01);
    REQUIRE(grid.next_change().has_value());
    CHECK(grid.next_change()->what == "plays");
    CHECK(grid.next_change()->left == "5.2.0");
    REQUIRE(grid.waiting_action(track).has_value());
    CHECK(grid.waiting_action(track)->coming == "plays");
    CHECK(grid.waiting_action(track)->left == "5.2.0");
    CHECK(bench.session->inputs().view(voice).arm == InputModel::Arm::records);

    // Nothing takes its place, and it cannot go.
    const std::size_t scenes = grid.scene_count();
    grid.remove_scene(0);
    CHECK(grid.scene_count() == scenes);
    CHECK(grid.take_remark().ends_with("it cannot be deleted."));
    grid.move_scene(0, 2);
    CHECK(grid.take_remark().ends_with("it cannot be moved."));
    CHECK(grid.remove_track(track) == "Voice is being recorded: it cannot be deleted.");
    CHECK(grid.import_file(track, 0, bench.folder.path() / "nothing.wav")
          == "Voice is being recorded in that Slot.");

    REQUIRE(grid.press_launch_selection());
    bench.run(256);
    CHECK(grid.slot(track, 0).record == Record::ends);
    CHECK(grid.slot(track, 0).record_words.starts_with("Ends 0."));
    CHECK(grid.slot(track, 0).record_more == "3 bars");
    bench.run(second);
    wait_written(bench);
    CHECK(grid.slot(track, 0).filled);
    CHECK(grid.slot(track, 0).playing);
    CHECK(grid.slot(track, 0).record == Record::no);
    CHECK(audio_in(bench, voice, 0).region_end_tick() == 3 * bar);
}

TEST_CASE("With Lock on, an armed track still records into its empty Slots", "[app][GRID-72][UI-154]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    bench.session->edit_lock().set(true);
    SlotRecorder& slots = bench.session->slots();
    slots.set_bars(1);
    REQUIRE(slots.press(voice, 0).empty());
    bench.run(3 * second);
    wait_written(bench);
    CHECK_FALSE(bench.project().track(voice).slots[0].empty());
}

TEST_CASE("Closing the Project while a Slot is recorded keeps what there is", "[app][GRID-79][REC-34]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    REQUIRE(bench.session->slots().press(voice, 0).empty());
    bench.run(3 * second);
    bench.session->finish_recordings();
    CHECK_FALSE(bench.session->slots().busy());
    const AudioClip& clip = audio_in(bench, voice, 0);
    CHECK(clip.audio->frames() > 2 * second);
    CHECK(std::abs(clip.region_end_tick() - 3 * bar / 2) < beat / 4);
}

TEST_CASE("A Slot whose recording has just ended is no clip to work on until it is in the Project",
          "[app][GRID-72][GRID-73]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    SlotRecorder& slots = bench.session->slots();
    GridModel grid(bench.session->editor(), bench.engine);
    grid.set_slot_recorder(&slots, nullptr);
    const std::size_t track = grid.track_position(voice).value();
    grid.select_slot(track, 0);
    slots.set_bars(1);
    REQUIRE(slots.press(voice, 0).empty());
    for (int n = 0; n < 2'000; ++n) {
        if (const auto now = slots.at(voice, 0); now && now->state == SlotRecorder::State::ends) {
            break;
        }
        bench.run(256);
    }
    REQUIRE(slots.at(voice, 0)->state == SlotRecorder::State::ends);
    REQUIRE(bench.project().track(voice).slots[0].empty());

    CHECK(grid.slot(track, 0).filled); // it looks like one
    CHECK_FALSE(grid.holds_clip(track, 0));
    CHECK(grid.selection().kind == GridModel::Selection::Kind::empty_slot);
    CHECK_FALSE(grid.delete_selection());
    CHECK_FALSE(grid.duplicate_selection());
    CHECK(grid.copied(track, 0).rows.empty());

    wait_written(bench);
    CHECK(grid.holds_clip(track, 0));
    CHECK(grid.selection().kind == GridModel::Selection::Kind::clip);
}
