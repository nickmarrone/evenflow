// SPDX-License-Identifier: AGPL-3.0-or-later

// What comes in on the tracks and which of them are armed, as the window shows it (UI-140,
// UI-141, IO-8), what grows while it is recorded (UI-144), and the room on the disk (UI-146).

#include "recording_bench.hpp"
#include "../support/device.hpp"

#include <evenflow/app/input_model.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/app/upkeep.hpp>
#include <evenflow/engine/recorder_disk.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using evenflow::test::set_midi_inputs;

using namespace evenflow::test;
using Arm = InputModel::Arm;

namespace {

// A disk with room for so much, that takes everything.
class SmallDisk final : public RecorderDisk {
public:
    std::uint64_t left = 0;
    std::unique_ptr<RecorderFile> create(const std::filesystem::path& file) override
    {
        return disk_.create(file);
    }
    std::uint64_t room(const std::filesystem::path&) override { return left; }

private:
    FileSystemDisk disk_;
};

} // namespace

TEST_CASE("Arm says what a track can record, and a click changes only that one",
          "[app][UI-140][TRK-37]")
{
    Bench bench;
    Project& project = bench.project();
    TrackId voice{};
    TrackId gone{};
    TrackId empty{};
    TrackId keys{};
    TrackId group{};
    (void)bench.session->editor().edit("Tracks", [&] {
        voice = project.add_audio_track("Voice");
        project.set_hardware_input(voice, "Mic");
        gone = project.add_audio_track("Gone");
        project.set_hardware_input(gone, "Spdif");
        empty = project.add_audio_track("Empty");
        keys = project.add_midi_track("Keys");
        group = project.add_group("Band");
    });
    InputModel& inputs = bench.session->inputs();
    CHECK(inputs.view(voice).arm == Arm::off);
    CHECK(inputs.view(gone).arm == Arm::missing);
    CHECK(inputs.view(empty).arm == Arm::no_input);
    CHECK(inputs.view(keys).arm == Arm::off);
    CHECK(inputs.view(group).arm == Arm::none);

    CHECK(inputs.click(voice, false).empty());
    CHECK(inputs.click(keys, false).empty());
    CHECK(inputs.view(voice).arm == Arm::armed);
    CHECK(inputs.armed_count() == 2);
    CHECK(inputs.click(empty, false).find("Empty has no input") == 0);
    CHECK(inputs.click(gone, true).find("Spdif") != std::string::npos);
    CHECK(inputs.armed_count() == 2);
    CHECK(inputs.click(keys, true).empty()); // it stays, and the other does not
    CHECK(inputs.view(keys).arm == Arm::armed);
    CHECK(inputs.view(voice).arm == Arm::off);
    CHECK(inputs.click(keys, false).empty());
    CHECK(inputs.armed_count() == 0);

    CHECK(inputs.click(voice, false).empty());
    bench.start();
    bench.run(4'096);
    CHECK(inputs.view(voice).arm == Arm::records);
    CHECK(inputs.view(keys).arm == Arm::off);
    CHECK(bench.record().recorded_tracks() == 1);
    (void)bench.stop();
    CHECK(inputs.view(voice).arm == Arm::armed);
    inputs.disarm_all();
    CHECK(inputs.armed_count() == 0);
}

TEST_CASE("The level of an input stands beside the track's while it is armed or heard",
          "[app][UI-141][IO-8]")
{
    Bench bench;
    (void)bench.noise(0, second);
    TrackId voice = bench.armed("Voice", "Mic");
    TrackId other{};
    (void)bench.session->editor().edit("Other", [&] {
        other = bench.project().add_audio_track("Other");
        bench.project().set_hardware_input(other, "Mic");
        bench.project().set_input_monitor(other, InputMonitor::off);
    });
    InputModel& inputs = bench.session->inputs();
    REQUIRE(bench.engine.transport().play());
    bench.run(second / 2);
    inputs.update(0.1);
    CHECK(inputs.view(voice).shown);
    CHECK_FALSE(inputs.view(voice).stereo);
    const double level = inputs.view(voice).level.left.peak_db;
    CHECK(level > -30.0);
    CHECK_FALSE(inputs.view(other).shown);
    // Both show the same sound, which is read once.
    CHECK(inputs.click(other, false).empty());
    bench.run(4'096);
    inputs.update(0.1);
    CHECK(inputs.view(other).level.left.peak_db > -30.0);
    CHECK(inputs.view(voice).level.left.peak_db >= inputs.view(other).level.left.peak_db);
    CHECK(inputs.click(voice, false).empty());
    inputs.update(0.1);
    CHECK_FALSE(inputs.view(voice).shown);
}

TEST_CASE("A MIDI Track shows the notes that come in", "[app][UI-141]")
{
    Bench bench;
    set_midi_inputs(bench.engine, {{.name = "Keyboard"}});
    TrackId keys{};
    (void)bench.session->editor().edit("Keys", [&] {
        keys = bench.project().add_midi_track("Keys");
        bench.project().set_track_midi_input(
            keys, {.port = "Keyboard", .monitor = InputMonitor::on});
    });
    bench.run(256);
    InputModel& inputs = bench.session->inputs();
    inputs.update(0.1);
    CHECK(inputs.view(keys).shown);
    CHECK(inputs.view(keys).notes);
    CHECK(inputs.view(keys).note_level == 0.0);
    bench.device->send_midi(0, bench.device->frames_run(), MidiMessage::note_on(0, 60, 127));
    bench.run(1'024);
    inputs.update(0.1);
    CHECK(inputs.view(keys).note_level == Catch::Approx(1.0));
}

TEST_CASE("What is recorded can be seen as it grows", "[app][UI-144]")
{
    Bench bench;
    bench.clicks(beat, 10);
    const TrackId voice = bench.armed("Voice", "Mic");
    set_midi_inputs(bench.engine, {{.name = "Keyboard"}});
    TrackId keys{};
    (void)bench.session->editor().edit("Keys", [&] {
        keys = bench.project().add_midi_track("Keys");
        bench.project().set_track_midi_input(keys, {.port = "Keyboard"});
    });
    bench.run(256);
    bench.engine.recorder().arm(keys, true);
    CHECK(bench.record().growing().empty());
    bench.start();
    bench.device->send_midi(0, bench.started + second / 2, MidiMessage::note_on(0, 60, 100));
    bench.run(2 * second); // four beats
    const auto growing = bench.record().growing();
    REQUIRE(growing.size() == 2);
    const auto& sound = growing[0].midi ? growing[1] : growing[0];
    const auto& notes = growing[0].midi ? growing[0] : growing[1];
    CHECK(sound.track == voice);
    CHECK(sound.from == 0);
    CHECK(std::abs(sound.until - 4 * beat) < beat / 20);
    // In sixteenths: the click is in the first of each beat, or a peak's length before it.
    const auto peaks = sound.peaks(0.0, static_cast<double>(beat) / 4.0, 16);
    REQUIRE(peaks.size() == 16);
    for (const std::size_t n : {std::size_t{4}, std::size_t{8}, std::size_t{12}}) {
        CHECK(std::max({peaks[n - 1].max, peaks[n].max, -peaks[n].min}) > 0.05f);
        CHECK(std::max(peaks[n + 2].max, -peaks[n + 2].min) < 0.05f);
    }
    CHECK(notes.track == keys);
    REQUIRE(notes.notes.size() == 1);
    CHECK(std::abs(notes.notes.front().start - beat) < beat / 20);
    CHECK(notes.notes.front().start + notes.notes.front().length == notes.until - notes.from);

    bench.engine.performance().report_xrun();
    bench.run(second);
    const auto after = bench.record().growing();
    const auto with_gap = std::ranges::find_if(after, [](const auto& one) { return !one.midi; });
    REQUIRE(with_gap != after.end());
    REQUIRE(with_gap->gaps.size() == 1);
    CHECK(std::abs(with_gap->gaps.front() - 4 * beat) < beat / 10);
    (void)bench.stop();
    CHECK(bench.record().growing().empty());
}

TEST_CASE("The mark of a dropout can be dismissed", "[app][UI-146][REC-32]")
{
    Bench bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    bench.start();
    bench.run(second);
    bench.engine.performance().report_xrun();
    bench.run(second);
    (void)bench.stop();
    REQUIRE(bench.clips(voice).size() == 1);
    REQUIRE(audio(bench.clips(voice).front()).gaps.size() == 1);
    (void)bench.session->editor().edit("Dismiss", [&] {
        bench.project().dismiss_gaps(bench.clips(voice).front().id());
    });
    CHECK(audio(bench.clips(voice).front()).gaps.empty());
    CHECK(bench.session->undo());
    CHECK(audio(bench.clips(voice).front()).gaps.size() == 1);
}

TEST_CASE("The room on the disk is told while a track is armed", "[app][UI-146][REC-31]")
{
    constexpr std::uint64_t spared = 100'000'000;
    constexpr std::uint64_t minute = 60ull * 48'000 * sizeof(float); // of one channel
    const auto disk = std::make_shared<SmallDisk>();
    Bench bench;
    StatusModel status;
    Upkeep upkeep(bench.engine, *bench.session, status);
    const auto look = [&](std::uint64_t minutes) {
        disk->left = spared + minutes * minute;
        std::this_thread::sleep_for(std::chrono::milliseconds(1'010)); // it looks once a second
        bench.record().poll();
        upkeep.tick();
    };
    const auto listed = [&] {
        return std::ranges::any_of(status.entries(), [](const StatusModel::Entry& entry) {
            return entry.problem.kind == ProblemKind::recording_disk;
        });
    };
    bench.record().set_disk(disk);
    look(52);
    CHECK_FALSE(bench.record().seconds_left().has_value()); // nothing is armed
    const TrackId voice = bench.armed("Voice", "Mic");
    look(52);
    REQUIRE(bench.record().seconds_left().has_value());
    CHECK(*bench.record().seconds_left() == Catch::Approx(52.0 * 60.0));
    CHECK_FALSE(listed());
    look(9);
    CHECK(listed());
    look(61);
    CHECK_FALSE(bench.record().seconds_left().has_value());
    CHECK_FALSE(listed());

    disk->left = spared + minute / 2;
    bench.record().toggle();
    CHECK(bench.record().state() == State::off);
    const auto refused = bench.record().take_result();
    REQUIRE(refused.has_value());
    CHECK(refused->message.find("less than a minute") != std::string::npos);
    bench.engine.recorder().arm(voice, false); // without sound there is nothing to want room for
    bench.record().toggle();
    CHECK(bench.record().state() == State::waits);
    bench.record().toggle();
}

TEST_CASE("The selected tracks are armed together, and disarmed", "[app][UI-156][TRK-37]")
{
    Bench bench;
    InputModel& inputs = bench.session->inputs();
    const TrackId voice = bench.armed("Voice", "Mic");
    const TrackId line = bench.armed("Second", "Line");
    CHECK(inputs.switch_armed({voice, line}).empty());
    CHECK(inputs.armed_count() == 0);
    // One that has no input is left out, and said to have none if it is alone.
    CHECK(inputs.switch_armed({bench.song, voice, line}).empty());
    CHECK(inputs.armed_count() == 2);
    CHECK(inputs.switch_armed({bench.song}).find("has no input") != std::string::npos);
    CHECK_FALSE(inputs.switch_armed({}).empty());
    // What is not armed yet comes first.
    (void)inputs.click(line, false);
    CHECK(inputs.switch_armed({voice, line}).empty());
    CHECK(inputs.armed_count() == 2);
    // Under Lock they can only be disarmed.
    bench.session->edit_lock().set(true);
    CHECK(inputs.switch_armed({voice, line}).empty());
    CHECK(inputs.armed_count() == 0);
    CHECK(inputs.switch_armed({voice, line}).empty());
    CHECK(inputs.armed_count() == 0);
}
