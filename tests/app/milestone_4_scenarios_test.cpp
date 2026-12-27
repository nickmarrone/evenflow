// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios of milestone 4 that go through much at once. The others are with what
// they are about: docs/spec/m4/coverage.md says where.

#include "recording_bench.hpp"
#include "../support/device.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/slot_notes.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using evenflow::test::set_hardware_inputs;
using evenflow::test::set_midi_inputs;

using namespace evenflow::test;

namespace {

constexpr Tick bar = 4 * beat;

EffectDevice gear_with(const std::string& output, const std::string& input)
{
    EffectDevice gear = EffectDevice::of(EffectKind::hardware_effect);
    gear.cables.output = output;
    gear.cables.input = input;
    return gear;
}

TrackId add_keys(Bench& bench, const std::string& name)
{
    set_midi_inputs(bench.engine, {{.name = "Keyboard"}});
    TrackId keys{};
    (void)bench.session->editor().edit("Keys", [&] {
        keys = bench.project().add_midi_track(name);
        bench.project().set_track_midi_input(keys, MidiInputSource{.port = "Keyboard"});
    });
    bench.run(256);
    bench.engine.recorder().arm(keys, true);
    return keys;
}

} // namespace

TEST_CASE("Acceptance scenario 44: a click is recorded on its tick beside a latent Device",
          "[app][REC-12][TEST-18][acceptance][scenario-44]")
{
    const std::uint32_t buffer = GENERATE(16U, 128U, 441U, 4096U);
    const bool told = GENERATE(true, false);
    CAPTURE(buffer, told);
    const LoopbackDevice::Latency latency =
        told ? LoopbackDevice::Latency{.input = 2'500, .output = 3'100, .hidden = 0}
             : LoopbackDevice::Latency{.input = 1'000, .output = 3'900, .hidden = 700};
    Bench bench(buffer, latency, told ? 0 : 700, [](Bench& of) {
        // Gear that takes 2000 samples, on a track of its own: all others wait for it.
        set_hardware_inputs(of.engine, {{.name = "Mic", .left = 0, .right = {}},
                                       {.name = "Line", .left = 1, .right = {}, .trip_frames = 2'000}});
        const TrackId other = of.project().add_audio_track("Gear");
        of.project().add_device(other, gear_with("Nowhere", "Line"));
    });
    bench.clicks(beat, 6);
    const std::vector tracks{bench.armed("One", "Mic"), bench.armed("Two", "Mic"),
                             bench.armed("Three", "Mic")};
    bench.start();
    bench.run(3 * second);
    CHECK(bench.stop().written);
    for (const TrackId track : tracks) {
        REQUIRE(bench.clips(track).size() == 1);
        const TimelineClip& clip = bench.clips(track).front();
        const auto found = clicks_in(audio(clip).audio->channel(0));
        REQUIRE(found.size() >= 4);
        for (std::size_t n = 0; n < found.size(); ++n) {
            const double at = frame_at(clip, beat + static_cast<Tick>(n) * beat);
            CHECK(std::abs(at - static_cast<double>(found[n])) <= 1.0);
        }
    }
}

TEST_CASE("Acceptance scenario 45: a band is recorded into the Timeline while the Grid plays",
          "[app][REC-10][REC-19][REC-35][acceptance][scenario-45]")
{
    Bench bench;
    bench.project().set_tempo(Tempo::from_bpm(240.0)); // a bar a second
    const std::vector<float> noise = bench.noise(0, 33 * second);
    std::vector<TrackId> band;
    for (int n = 1; n <= 8; ++n) {
        band.push_back(bench.armed("Input " + std::to_string(n), "Mic"));
    }
    const TrackId keys = add_keys(bench, "Keys");
    TrackId other{};
    DeviceId filter{};
    (void)bench.session->editor().edit("Other", [&] {
        other = bench.project().add_midi_track("Other");
        const ClipId clip = bench.project().create_midi_clip(other, 1).id;
        bench.project().set_midi_clip_length(clip, bar);
        filter = bench.project().add_device(other, EffectDevice::of(EffectKind::filter));
        // The Scene is launched on that track alone.
        for (const evenflow::engine::Track& track : bench.project().tracks()) {
            if (track.id != other) {
                bench.project().set_stop_mark(track.id, 1, false);
            }
        }
        bench.project().set_launch_quantization({});
    });
    bench.run(256);
    const PluginCatalog catalog;
    ChainModel chain{*bench.session, bench.engine, catalog};
    bench.session->grid().select_track(*bench.session->grid().track_position(other));
    bench.record().set_count_in(2);
    const std::size_t steps = bench.session->history().position();
    const std::string before = project_document(bench.project());

    bench.record().toggle();
    REQUIRE(bench.engine.transport().play());
    bench.run(second);
    CHECK(bench.engine.transport().state().count_in == 1);
    bench.run_until([&] { return bench.engine.transport().state().count_in == 0; });
    bench.run(256);
    // From here on the song is at its start, but for less than a block of the bench.
    const std::uint64_t now = bench.device->frames_run();
    const auto at = static_cast<double>(bench.engine.transport().state().tick);
    const auto heard = [&](double beats) {
        const double frames = (beats * static_cast<double>(beat) - at)
                              / static_cast<double>(beat) * 12'000.0;
        return now + bench.device->output_latency_frames() + static_cast<std::uint64_t>(frames);
    };
    bench.device->send_midi(0, heard(4.0), MidiMessage::note_on(0, 60, 100));
    bench.device->send_midi(0, heard(4.5), MidiMessage::pitch_bend(0, 12'000));
    bench.device->send_midi(0, heard(5.0), MidiMessage::control_change(0, 64, 127));
    bench.device->send_midi(0, heard(6.0), MidiMessage::note_off(0, 60));
    bench.device->send_midi(0, heard(7.0), MidiMessage::control_change(0, 64, 0));
    bench.run(4 * second);
    bench.session->grid().launch_scene(1);
    bench.run(8 * second);
    REQUIRE(chain.set_effect_setting(chain.view().target, filter, 1, 500.0).empty());
    bench.run(20 * second);
    const RecordModel::Result result = bench.stop();
    INFO(result.message);
    CHECK(result.written);
    CHECK(bench.session->history().position() == steps + 1);

    for (const TrackId track : band) {
        REQUIRE(bench.clips(track).size() == 1);
        const TimelineClip& clip = bench.clips(track).front();
        CHECK(clip.position == 0);
        CHECK(clip.end(bench.project().tempo_map()) >= 31 * bar);
        const auto recorded = audio(clip).audio->channel(0);
        const auto begins = static_cast<std::size_t>(std::llround(frame_at(clip, 0)));
        for (std::size_t n = 0; n < 31 * second; n += 101) {
            if (recorded[begins + n] != noise[n]) {
                CAPTURE(n);
                CHECK(recorded[begins + n] == noise[n]);
                break;
            }
        }
    }
    REQUIRE(bench.clips(keys).size() == 1);
    const TimelineClip& played = bench.clips(keys).front();
    const MidiClip& notes = *played.clip.midi();
    REQUIRE(notes.notes.size() == 1);
    CHECK(std::abs(played.position - notes.start + notes.notes[0].start - 4 * beat) < beat / 100);
    CHECK(std::abs(notes.notes[0].length - 2 * beat) < beat / 100);
    CHECK(notes.controllers.size() == 2);
    REQUIRE(bench.clips(other).size() == 1);
    CHECK(bench.clips(other).front().position % bar == 0);
    CHECK(bench.project().lanes().size() == 1);

    const std::string after = project_document(bench.project());
    REQUIRE(bench.session->undo());
    CHECK(project_document(bench.project()) == before);
    REQUIRE(bench.session->redo());
    CHECK(project_document(bench.project()) == after);
}

TEST_CASE("Acceptance scenario 48: loops are made on stage, and Lock holds back the rest",
          "[app][GRID-72][GRID-76][UI-154][acceptance][scenario-48]")
{
    Bench bench;
    const TrackId keys = add_keys(bench, "Keys");
    const TrackId voice = bench.armed("Voice", "Mic");
    const TrackId second_voice = bench.armed("Second", "Mic");
    const TrackId unarmed = bench.armed("Unarmed", "Line");
    bench.engine.recorder().arm(unarmed, false);
    ClipId loop{};
    ClipId other{};
    (void)bench.session->editor().edit("Clips", [&] {
        loop = bench.project().create_midi_clip(keys, 0).id;
        bench.project().set_midi_clip_length(loop, bar);
        bench.project().set_launch_quantization({});
        const auto file = bench.folder.path() / "other.wav";
        write_file(file, float_wav_file(48'000, {std::vector<float>(60 * second, 0.01F)}));
        other = bench.project().import_audio_clip(second_voice, 3, file).id;
    });
    bench.run(256);
    SlotRecorder& slots = bench.session->slots();
    SlotNotes& notes = bench.session->slot_notes();
    bench.record().toggle();
    notes.press(keys, 0); // which launches it, and that starts the transport
    REQUIRE(notes.adds(keys, 0));
    for (int pass = 0; pass < 3; ++pass) {
        const std::uint64_t now = bench.device->frames_run();
        const auto pitch = static_cast<std::uint8_t>(60 + pass);
        bench.device->send_midi(0, now + second / 2, MidiMessage::note_on(0, pitch, 90));
        bench.device->send_midi(0, now + second, MidiMessage::note_off(0, pitch));
        bench.run(2 * second);
        std::this_thread::sleep_for(std::chrono::milliseconds(110));
    }
    notes.press(keys, 0);
    const auto notes_there = [&] {
        return bench.project().track(keys).slots[0].clip.midi()->notes.size();
    };
    CHECK(notes_there() == 3);

    bench.session->edit_lock().set(true);
    int held = 0;
    bench.session->edit_lock().on_held_back = [&held] { ++held; };
    slots.set_bars(4);
    REQUIRE(slots.press(voice, 0).empty());
    slots.set_bars(2);
    REQUIRE(slots.press(second_voice, 0).empty());
    notes.press(keys, 0);
    CHECK_FALSE(notes.adds(keys, 0));
    CHECK(held == 1);
    (void)bench.session->inputs().click(unarmed, false);
    CHECK_FALSE(bench.engine.recorder().is_armed(unarmed));
    CHECK(held == 2);
    CHECK(notes_there() == 3);
    bench.run_until([&] { return !slots.busy(); });
    const auto in_slot = [&](TrackId track, std::size_t scene) -> const AudioClip& {
        const Slot& slot = bench.project().track(track).slots.at(scene);
        REQUIRE_FALSE(slot.empty());
        return *slot.clip.audio();
    };
    CHECK(in_slot(voice, 0).region_end_tick() == 4 * bar);
    CHECK(in_slot(second_voice, 0).region_end_tick() == 2 * bar);
    CHECK(bench.engine.playback(voice).clip == in_slot(voice, 0).id);

    // A launch ends one that still runs.
    slots.set_bars(0);
    REQUIRE(slots.press(second_voice, 1).empty());
    bench.run(3 * second);
    bench.session->grid().launch_scene(3);
    bench.run_until([&] { return !slots.busy(); });
    CHECK(in_slot(second_voice, 1).region_end_tick() % bar == 0);
    bench.run(2 * second);
    CHECK(bench.engine.playback(second_voice).clip == other);
    CHECK(held == 2);

    // It was on all the while.
    const RecordModel::Result result = bench.stop();
    INFO(result.message);
    CHECK(result.written);
    CHECK_FALSE(bench.clips(keys).empty());
    CHECK_FALSE(bench.clips(voice).empty());
    CHECK(bench.clips(second_voice).size() >= 3);
    bench.session->edit_lock().set(false);
}

TEST_CASE("Acceptance scenario 59: a Project with all of this is saved, moved and opened without "
          "its hardware",
          "[app][PRJ-48][PRJ-49][acceptance][scenario-59]")
{
    Bench bench;
    bench.clicks(0, 8);
    const TrackId voice = bench.armed("Voice", "Mic");
    const TrackId keys = add_keys(bench, "Keys");
    (void)bench.session->editor().edit("Hardware", [&] {
        Project& project = bench.project();
        project.add_device(voice, gear_with("To gear", "Line"));
        EffectDevice instrument = EffectDevice::of(EffectKind::hardware_instrument);
        instrument.cables.midi_port = "Synth";
        instrument.cables.input = "Both";
        project.add_device(keys, instrument);
        project.set_placed_as_heard(voice, true);
        project.set_loop_range({.start = 0, .end = bar});
        project.set_loops(true);
    });
    // Two passes, which are takes, and one into a Slot.
    bench.start();
    bench.device->send_midi(0, bench.device->frames_run() + second / 4,
                            MidiMessage::note_on(0, 60, 90));
    bench.device->send_midi(0, bench.device->frames_run() + second / 2,
                            MidiMessage::pitch_bend(0, 10'000));
    bench.device->send_midi(0, bench.device->frames_run() + second, MidiMessage::note_off(0, 60));
    bench.run(5 * second);
    CHECK(bench.stop().written);
    REQUIRE(bench.session->slots().press(voice, 0).empty());
    bench.run(2 * second);
    bench.engine.transport().stop();
    bench.run_until([&] { return !bench.session->slots().busy(); });
    REQUIRE_FALSE(bench.project().track(voice).takes.empty());
    REQUIRE_FALSE(bench.project().track(voice).slots[0].empty());

    bench.session->save_as(bench.folder.path() / "Saved");
    const std::string saved = project_document(bench.project());
    CHECK(project_document(open_project(bench.folder.path() / "Saved")) == saved);
    bench.session->save_as(bench.folder.path() / "Elsewhere");
    std::filesystem::rename(bench.folder.path() / "Elsewhere", bench.folder.path() / "Moved");

    // On a computer that has none of it.
    Engine bare;
    ProjectSession there{bare, bench.folder.path() / "scratch"};
    there.open(bench.folder.path() / "Moved");
    const Track& track = there.project().track(voice);
    CHECK(track.audio_input.hardware == "Mic");
    CHECK_FALSE(bare.recorder().can_arm(voice));
    CHECK(track.takes.size() == bench.project().track(voice).takes.size());
    for (const auto& row : track.takes) {
        for (const TimelineClip& take : row) {
            REQUIRE(take.clip.audio()->audio != nullptr); // the files came along
        }
    }
    CHECK(project_document(there.project()) == project_document(bench.project()));
}
