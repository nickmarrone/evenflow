// SPDX-License-Identifier: AGPL-3.0-or-later

// Pads that launch Slots and Scenes (GRID-80, GRID-82), on which sample, and what their
// velocity does to a clip (GRID-81).

#include "../support/device.hpp"
#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t block_frames = 64;
constexpr std::size_t beat = 24'000; // frames at 120 BPM
constexpr std::size_t tick = 25;     // likewise
constexpr std::size_t burst = 400;   // frames of sound at a clip's start
constexpr LaunchQuantization every_beat{.grid = QuantizationGrid::quarter_note};

PadMapping one_pad(std::uint8_t note, std::optional<TrackId> track, std::optional<SceneId> scene)
{
    return {.port = "Pads",
            .control = {.kind = ControlKind::note, .number = note},
            .last = note,
            .track = track,
            .scene = scene};
}

// What the engine plays, kept.
class Heard final : public AudioCallback {
public:
    explicit Heard(Engine& engine) : engine_(engine) {}
    void prepare(const AudioFormat& format) override { engine_.prepare(format); }
    void process(const AudioBlock& block) noexcept override
    {
        engine_.process(block);
        for (std::size_t n = 0; n < block.outputs.size() && n < sound.size(); ++n) {
            sound[n].insert(sound[n].end(), block.outputs[n], block.outputs[n] + block.frames);
        }
    }
    void release() noexcept override { engine_.release(); }

    std::vector<std::vector<float>> sound{2};

private:
    Engine& engine_;
};

// Two Audio Tracks and a MIDI Track with three Scenes. Each clip of the first two begins with a
// short burst, on the left for the first track and on the right for the second.
struct Rig {
    Rig()
        : heard(engine), device(heard, AudioFormat{.sample_rate = 48'000.0,
                                                   .max_block_frames = block_frames,
                                                   .input_channels = 0,
                                                   .output_channels = 2,
                                                   .midi_output_ports = 1,
                                                   .midi_input_ports = 1})
    {
        const std::vector<float> silence(400'000, 0.0F);
        std::vector<float> sound = silence;
        std::fill_n(sound.begin(), burst, 0.5F);
        const auto left = folder.write("left.wav", float_wav_file(48'000, {sound, silence}));
        const auto right = folder.write("right.wav", float_wav_file(48'000, {silence, sound}));
        for (std::size_t scene = 0; scene < 3; ++scene) {
            add(first, scene, left);
            add(second, scene, right);
        }
        project.set_launch_quantization(every_beat);
        DeviceConnections connections = engine.connections();
        connections.midi_outputs = {{"Out"}};
        connections.midi_inputs = {{.name = "Pads", .remote = true}};
        engine.connect(std::move(connections));
        project.set_track_midi_output(notes, MidiOutputTarget{.port = "Out", .channel = 1});
    }
    ~Rig() { device.stop(); }

    void add(TrackId track, std::size_t scene, const std::filesystem::path& file)
    {
        (void)project.import_audio_clip(track, scene, file);
        project.set_clip_launch_quantization(project.clip_at(track, scene), every_beat);
    }
    ClipId clip(TrackId track, std::size_t scene) { return project.clip_at(track, scene); }
    SceneId scene(std::size_t n) { return project.scenes().at(n).id; }
    void go()
    {
        engine.update(project);
        device.step(block_frames);
    }
    // They arrive one buffer before the frame on which the engine has them.
    void press(std::uint8_t pad, std::size_t frame, std::uint8_t velocity = 127)
    {
        device.send_midi(0, frame - block_frames, MidiMessage::note_on(9, pad, velocity));
    }
    void let_go(std::uint8_t pad, std::size_t frame)
    {
        device.send_midi(0, frame - block_frames, MidiMessage::note_off(9, pad));
    }
    void run_to(std::size_t frame) { device.step(frame - device.frames_run()); }
    // The frames on which a clip of the first track started, or of the second.
    std::vector<std::size_t> starts(std::size_t channel = 0)
    {
        const std::vector<float>& sound = heard.sound[channel];
        std::vector<std::size_t> found;
        for (std::size_t n = 1; n < sound.size(); ++n) {
            if (sound[n] != 0.0F && sound[n - 1] == 0.0F) {
                found.push_back(n);
            }
        }
        return found;
    }

    using Starts = std::vector<std::size_t>;
    TempFolder folder;
    Project project{folder.path(), 3};
    TrackId first = evenflow::test::add_unity_track(project, "Left");
    TrackId second = evenflow::test::add_unity_track(project, "Right");
    TrackId notes = project.add_midi_track("Notes");
    Engine engine;
    Heard heard;
    LoopbackDevice device;
};

} // namespace

TEST_CASE("A pad finds its place in a block, whichever way the rows are counted",
          "[engine][GRID-80]")
{
    PadMapping block{.port = "Pads",
                     .control = {.kind = ControlKind::note, .number = 36},
                     .last = 51,
                     .track = TrackId{1},
                     .across = 4,
                     .down = 4};
    CHECK_FALSE(refusal(block));
    const auto pad = [&](std::uint8_t note) -> std::optional<std::size_t> {
        const auto hit = block.hit(MidiMessage::note_on(0, note, 100));
        return hit ? std::optional(hit->pad) : std::nullopt;
    };
    CHECK(pad(36) == 0U);
    CHECK(pad(41) == 5U);
    CHECK(pad(51) == 15U);
    CHECK_FALSE(pad(52));
    CHECK_FALSE(pad(35));

    // From the bottom: the first pad is at the top left.
    block.control.number = 48;
    block.last = 39;
    CHECK_FALSE(refusal(block));
    CHECK(pad(48) == 0U);
    CHECK(pad(47) == 7U);
    CHECK(pad(36) == 12U);
    CHECK(pad(39) == 15U);

    // Rows with numbers between them.
    block.control.number = 11;
    block.last = 44;
    CHECK_FALSE(refusal(block));
    CHECK(pad(22) == 5U);
    CHECK_FALSE(pad(15));

    const auto hit = block.hit(MidiMessage::note_on(0, 11, 64));
    REQUIRE(hit);
    CHECK(hit->down);
    CHECK(hit->velocity == Catch::Approx(64.0 / 127.0));
    CHECK_FALSE(block.hit(MidiMessage::note_off(0, 11))->down);
    CHECK_FALSE(block.hit(MidiMessage::note_on(0, 11, 0))->down);
    // A button has no velocity.
    const PadMapping button{.port = "Pads", .control = {.number = 20}, .last = 20};
    CHECK(button.hit(MidiMessage::control_change(0, 20, 70))->velocity == 1.0);
}

TEST_CASE("A mapping of pads that cannot be is refused", "[engine][GRID-80]")
{
    Rig rig;
    Project& project = rig.project;
    const PadMapping good = one_pad(36, rig.first, rig.scene(0));
    const auto refused = [&](auto change) {
        PadMapping bad = good;
        change(bad);
        CHECK_THROWS_AS(project.add_pad_mapping(bad), std::invalid_argument);
    };
    refused([](PadMapping& pads) { pads.port.clear(); });
    refused([](PadMapping& pads) { pads.control = {.kind = ControlKind::pitch_bend}; });
    refused([](PadMapping& pads) { pads.last = 37; });
    refused([](PadMapping& pads) { pads.down = 0; });
    refused([](PadMapping& pads) { pads.across = 129; });
    refused([](PadMapping& pads) { // rows on top of each other
        pads.across = 4;
        pads.down = 2;
        pads.last = 41;
    });
    refused([](PadMapping& pads) { // Scenes beside each other
        pads.track.reset();
        pads.across = 2;
        pads.last = 37;
    });
    PadMapping gone = good;
    gone.track = TrackId{99'999};
    CHECK_THROWS_AS(project.add_pad_mapping(gone), std::out_of_range);
    gone = good;
    gone.scene = SceneId{99'999};
    CHECK_THROWS_AS(project.add_pad_mapping(gone), std::out_of_range);
    CHECK(project.pad_mappings().empty());
}

TEST_CASE("Mappings of pads are saved, undone, and go with what they launch",
          "[engine][GRID-80][MAP-4][MAP-11][PRJ-3]")
{
    Rig rig;
    Project& project = rig.project;
    PadMapping block{.port = "Pads",
                     .control = {.kind = ControlKind::note, .number = 36, .channel = 10},
                     .last = 41,
                     .track = rig.first,
                     .scene = rig.scene(0),
                     .across = 2,
                     .down = 3};
    const PadMappingId id = project.add_pad_mapping(block);
    PadMapping scenes = one_pad(60, std::nullopt, std::nullopt);
    scenes.passes_on = true;
    const PadMappingId other = project.add_pad_mapping(scenes);
    project.set_clip_velocity_to_volume(rig.clip(rig.first, 0), 0.75);
    CHECK_THROWS_AS(project.set_clip_velocity_to_volume(rig.clip(rig.first, 0), 1.5),
                    std::invalid_argument);

    const Project opened = read_project_document(project_document(project), rig.folder.path());
    CHECK(opened.pad_mappings() == project.pad_mappings());
    CHECK(opened.pad_mappings().size() == 2);
    CHECK(opened.tracks()[0].slots[0].clip->velocity_to_volume == 0.75);

    const ProjectSnapshot before = project.snapshot();
    // The block goes on from the next, as long as it has one.
    project.remove_scene(0);
    CHECK(project.pad_mappings()[0].scene == project.scenes()[0].id);
    project.remove_track(rig.first);
    CHECK(project.pad_mappings()[0].track == rig.second);
    CHECK(project.pad_mappings()[0].id == id);
    project.restore(before);
    CHECK(project.pad_mappings()[0].track == rig.first);

    project.remove_pad_mapping(id);
    CHECK_THROWS_AS(project.remove_pad_mapping(id), std::out_of_range);
    project.set_pad_mapping([&] {
        PadMapping one = one_pad(36, rig.second, rig.scene(1));
        one.id = other;
        return one;
    }());
    project.remove_scene(1);
    CHECK(project.pad_mappings().empty());
}

TEST_CASE("Mappings of switches are saved, undone, and go with what they switch",
          "[engine][MAP-15][MAP-4][MAP-11][PRJ-3]")
{
    using Kind = SwitchTarget::Kind;
    Rig rig;
    Project& project = rig.project;
    const TrackId back = project.add_return("Return");
    const DeviceId effect = project.add_device(rig.second, EffectDevice{});
    const DeviceId gate = project.add_device(rig.notes, PitchGateDevice{}); // has no switch
    const ControlMessages button{.number = 20};
    const auto add = [&](SwitchTarget target) {
        return project.add_switch_mapping({.port = "Pads", .control = button, .target = target});
    };
    const SwitchMappingId solo = add({.kind = Kind::solo, .track = rig.first});
    (void)add({.kind = Kind::arm, .track = rig.first});
    (void)add({.kind = Kind::cue, .track = back});
    (void)add({.kind = Kind::stop, .track = rig.second});
    (void)add({.kind = Kind::device, .device = effect});
    CHECK_THROWS_AS(add({.kind = Kind::device, .device = gate}), std::out_of_range);
    CHECK_THROWS_AS(add({.kind = Kind::arm, .track = back}), std::out_of_range);
    CHECK_THROWS_AS(add({.kind = Kind::stop, .track = back}), std::out_of_range);
    CHECK_THROWS_AS(add({.kind = Kind::device, .device = DeviceId{99'999}}), std::out_of_range);
    CHECK_THROWS_AS(
        project.add_switch_mapping({.port = "", .control = button, .target = {.track = rig.first}}),
        std::invalid_argument); // no port
    CHECK_THROWS_AS(project.add_switch_mapping({.port = "Pads",
                                                .control = button,
                                                .target = {.kind = Kind::stop, .track = rig.first},
                                                .follows = true}),
                    std::invalid_argument);
    SwitchMapping changed = project.switch_mappings()[0];
    changed.follows = true;
    changed.passes_on = true;
    project.set_switch_mapping(changed);

    const Project opened = read_project_document(project_document(project), rig.folder.path());
    CHECK(opened.switch_mappings() == project.switch_mappings());
    CHECK(opened.switch_mappings().size() == 5);

    const ProjectSnapshot before = project.snapshot();
    project.remove_device(rig.second, effect);
    CHECK(project.switch_mappings().size() == 4);
    project.remove_track(rig.first);
    CHECK(project.switch_mappings().size() == 2);
    project.restore(before);
    CHECK(project.switch_mappings().size() == 5);
    project.remove_switch_mapping(solo);
    CHECK_THROWS_AS(project.remove_switch_mapping(solo), std::out_of_range);
}

TEST_CASE("A press of a mapped switch is told with its time, and passed on only if it is to be",
          "[engine][MAP-15][MAP-2]")
{
    Rig rig;
    rig.project.set_track_midi_input(
        rig.notes, MidiInputSource{.port = "Pads", .monitor = InputMonitor::on});
    const bool passes_on = GENERATE(false, true);
    const SwitchMappingId id =
        rig.project.add_switch_mapping({.port = "Pads",
                                        .control = {.kind = ControlKind::note, .number = 50},
                                        .target = {.track = rig.first},
                                        .passes_on = passes_on});
    rig.go();
    const std::uint64_t at = rig.device.frames_run() + 100;
    rig.device.send_midi(0, at, MidiMessage::note_on(0, 50, 100));
    rig.device.send_midi(0, at + 48'000, MidiMessage::note_off(0, 50, 0));
    rig.device.step(50'000);
    const auto presses = rig.engine.controllers().take_presses();
    REQUIRE(presses.size() == 2);
    CHECK(presses[0].mapping == id);
    CHECK(presses[0].down);
    CHECK_FALSE(presses[1].down);
    CHECK(presses[1].seconds - presses[0].seconds == Catch::Approx(1.0).margin(1e-6));
    const auto& sent = rig.device.midi_events(0);
    CHECK(std::ranges::any_of(sent, [](const auto& event) {
              return event.message.is_note_on() && event.message.data1 == 50;
          }) == passes_on);
}

TEST_CASE("A pad launches its clip on the boundary's sample", "[engine][GRID-80][GRID-31]")
{
    Rig rig;
    rig.project.add_pad_mapping(one_pad(36, rig.first, rig.scene(0)));
    rig.go();
    REQUIRE(rig.engine.transport().play());
    rig.device.step(block_frames);
    rig.press(36, 10'000);
    rig.let_go(36, 12'000);
    rig.run_to(3 * beat);
    // The transport began on the second block.
    CHECK(rig.starts() == Rig::Starts{block_frames + beat});
    CHECK(rig.engine.playback(rig.first).clip == rig.clip(rig.first, 0));
}

TEST_CASE("Without quantization a pad's clip starts within a tick of it, and starts the transport",
          "[engine][GRID-80][MAP-10][TR-3]")
{
    const std::size_t at = GENERATE(as<std::size_t>{}, 5'000, 5'001, 5'037, 5'063);
    Rig rig;
    rig.project.set_clip_launch_quantization(rig.clip(rig.first, 0), LaunchQuantization::none());
    rig.project.add_pad_mapping(one_pad(36, rig.first, rig.scene(0)));
    rig.go();
    rig.press(36, at);
    rig.run_to(20'000);
    CHECK(rig.starts() == Rig::Starts{at});
    CHECK(rig.engine.transport().state().playing);
    // And once more, while it plays: on the first tick from there on.
    rig.press(36, 25'000 + at);
    rig.run_to(50'000);
    const Rig::Starts starts = rig.starts();
    REQUIRE(starts.size() == 2);
    CHECK(starts[1] >= 25'000 + at);
    CHECK(starts[1] < 25'000 + at + tick);
}

TEST_CASE("Gate, Toggle and Repeat work from a pad", "[engine][GRID-80][GRID-32][GRID-33][GRID-34]")
{
    Rig rig;
    const LaunchMode mode = GENERATE(LaunchMode::gate, LaunchMode::toggle, LaunchMode::repeat);
    rig.project.set_clip_launch_mode(rig.clip(rig.first, 0), mode);
    rig.project.add_pad_mapping(one_pad(36, rig.first, rig.scene(0)));
    rig.go();
    // The transport starts with the press, on that frame, and with it the clip.
    constexpr std::size_t at = 1'000;
    rig.press(36, at);
    rig.run_to(at + 2 * beat + beat / 2);
    CHECK(rig.starts()
          == (mode == LaunchMode::repeat ? Rig::Starts{at, at + beat, at + 2 * beat}
                                         : Rig::Starts{at}));
    rig.let_go(36, at + 2 * beat + beat / 2 + block_frames);
    rig.run_to(at + 3 * beat + 100);
    const auto playing = [&] { return rig.engine.playback(rig.first).clip.has_value(); };
    CHECK(playing() == (mode != LaunchMode::gate));
    CHECK(rig.starts().size() == (mode == LaunchMode::repeat ? 3 : 1));
    rig.press(36, at + 3 * beat + 1'000);
    rig.let_go(36, at + 3 * beat + 2'000);
    rig.run_to(at + 4 * beat + 100);
    // Repeat was pressed anew, a Gate let go before it began, and Toggle stopped.
    CHECK(playing() == (mode == LaunchMode::repeat));
}

TEST_CASE("A block of pads launches a block of Slots, from the selected Scene if it is to",
          "[engine][GRID-80]")
{
    Rig rig;
    PadMapping block{.port = "Pads",
                     .control = {.kind = ControlKind::note, .number = 36},
                     .last = 39,
                     .track = rig.first,
                     .across = 2,
                     .down = 2};
    SECTION("where it is mapped")
    {
        block.scene = rig.scene(1);
    }
    SECTION("where the selection is")
    {
        rig.engine.controllers().set_selected_scene(rig.scene(1));
    }
    rig.project.add_pad_mapping(block);
    rig.go();
    rig.press(36, 1'000);
    rig.press(39, 1'000);
    rig.run_to(5'000);
    CHECK(rig.engine.playback(rig.first).clip == rig.clip(rig.first, 1));
    CHECK(rig.engine.playback(rig.second).clip == rig.clip(rig.second, 2));
}

TEST_CASE("A pad lets go of the clip it pressed, wherever its block is by then and after an edit",
          "[engine][GRID-80][RT-2]")
{
    Rig rig;
    rig.project.set_clip_launch_mode(rig.clip(rig.first, 0), LaunchMode::gate);
    rig.project.add_pad_mapping(one_pad(36, rig.first, std::nullopt));
    rig.go();
    rig.press(36, 1'000);
    rig.run_to(5'000);
    CHECK(rig.engine.playback(rig.first).clip == rig.clip(rig.first, 0));
    rig.engine.controllers().set_selected_scene(rig.scene(2));
    rig.project.rename_scene(0, "Other");
    rig.engine.update(rig.project);
    rig.let_go(36, 6'000);
    rig.run_to(1'000 + beat + 1'000);
    CHECK_FALSE(rig.engine.playback(rig.first).clip);
}

TEST_CASE("A pad launches a Scene, and tells the window", "[engine][GRID-82]")
{
    Rig rig;
    for (const TrackId track : {rig.first, rig.second}) {
        rig.project.set_clip_velocity_to_volume(rig.clip(track, 1), 1.0);
    }
    rig.project.add_pad_mapping(one_pad(48, std::nullopt, rig.scene(1)));
    rig.go();
    rig.press(48, 1'000, 64);
    rig.run_to(5'000);
    CHECK(rig.starts(0) == Rig::Starts{1'000});
    CHECK(rig.starts(1) == Rig::Starts{1'000});
    for (const std::size_t channel : {std::size_t{0}, std::size_t{1}}) {
        CHECK(rig.heard.sound[channel][1'100] == Catch::Approx(0.5 * 64.0 / 127.0));
    }
    CHECK(rig.engine.controllers().take_pad_presses() == std::vector<PadPress>{{.track = {}, .scene = rig.scene(1)}});
    CHECK(rig.engine.controllers().take_pad_presses().empty());
}

TEST_CASE("An empty Slot's pad is left to the window, and is not played", "[engine][GRID-80][MAP-2]")
{
    Rig rig;
    rig.project.add_pad_mapping(one_pad(36, rig.notes, rig.scene(0)));
    rig.project.set_track_midi_input(rig.notes, MidiInputSource{.port = "Pads",
                                                                .channel = {},
                                                                .monitor = InputMonitor::on});
    rig.go();
    rig.press(36, 1'000);
    rig.let_go(36, 2'000);
    rig.press(37, 3'000);
    rig.run_to(5'000);
    CHECK(rig.engine.controllers().take_pad_presses()
          == std::vector<PadPress>{{.track = rig.notes, .scene = rig.scene(0)}});
    CHECK_FALSE(rig.engine.transport().state().playing);
    REQUIRE(rig.device.midi_events(0).size() == 1);
    CHECK(rig.device.midi_events(0)[0].message.data1 == 37);
}

TEST_CASE("Velocity turns down an audio clip by as much as the clip says, until the next launch",
          "[engine][GRID-81]")
{
    Rig rig;
    const double share = GENERATE(0.0, 0.5, 1.0);
    const ClipId clip = rig.clip(rig.first, 0);
    rig.project.set_clip_launch_quantization(clip, LaunchQuantization::none());
    rig.project.set_clip_velocity_to_volume(clip, share);
    rig.project.add_pad_mapping(one_pad(36, rig.first, rig.scene(0)));
    rig.go();
    rig.press(36, 1'000, 32);
    rig.run_to(5'000);
    CHECK(rig.heard.sound[0][1'100]
          == Catch::Approx(0.5 * (1.0 - share * (127.0 - 32.0) / 127.0)));
    // From the mouse it is as loud as ever.
    REQUIRE(rig.engine.press_clip(rig.first, clip));
    rig.run_to(10'000);
    const Rig::Starts starts = rig.starts();
    REQUIRE(starts.size() == 2);
    CHECK(rig.heard.sound[0][starts[1] + 100] == 0.5F);
}

TEST_CASE("Velocity turns down a MIDI clip's notes", "[engine][GRID-81]")
{
    Rig rig;
    const ClipId clip = rig.project.create_midi_clip(rig.notes, 0).id;
    rig.project.add_midi_note(clip, {.pitch = 60, .start = 0, .length = 100, .velocity = 100});
    rig.project.add_midi_note(clip, {.pitch = 62, .start = 200, .length = 100, .velocity = 1});
    rig.project.set_clip_velocity_to_volume(clip, 1.0);
    rig.project.add_pad_mapping(one_pad(36, rig.notes, rig.scene(0)));
    rig.go();
    rig.press(36, 1'000, 64);
    rig.run_to(1'000 + 400 * tick);
    std::vector<int> velocities;
    for (const auto& event : rig.device.midi_events(0)) {
        if (event.message.is_note_on()) {
            velocities.push_back(event.message.data2);
        }
    }
    CHECK(velocities == std::vector<int>{50, 1}); // never silent
}
