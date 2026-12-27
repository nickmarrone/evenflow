// SPDX-License-Identifier: AGPL-3.0-or-later

// Instrument Stacks in what the engine plays (STK-1): every Layer's Instrument gets the
// track's notes; and turning Devices into a Stack and back, which changes no sound
// (STK-2). The recorder instrument records what it gets in the Sandbox process (TEST-5).

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"
#include "../support/device.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::problems_of;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 64;
// Main, then the CV outputs "Pitch" and "Gate".
const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 4};
constexpr Tick quarter = ticks_per_quarter_note; // 24000 frames at 120 BPM

MidiNote note(int pitch, Tick start, Tick length)
{
    return MidiNote{.pitch = static_cast<std::uint8_t>(pitch),
                    .start = start,
                    .length = length,
                    .velocity = 100};
}

PluginDevice plugin(tp::Kind kind)
{
    const PluginInfo info = found_plugin(kind);
    return {.role = is_instrument(info) ? PluginRole::instrument : PluginRole::effect,
            .format = info.format,
            .plugin_id = info.id,
            .name = info.name};
}

// A note event: its frame, whether it starts, and its pitch.
using Event = std::tuple<std::int64_t, bool, std::int64_t>;

// A MIDI Track with a clip, played block by block.
struct Song {
    tp::ScopedLog log; // before the Sandbox starts
    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId track = project.add_midi_track("Notes");
    Engine engine;
    OfflineRenderer renderer{engine, format};
    RenderedChannels heard = RenderedChannels(4);

    Song()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        set_cv_outputs(engine, {{"Pitch", 2, 10.0}, {"Gate", 3, 10.0}});
        engine.plugins().set_hosting(
            PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                          .plugins = {found_plugin(tp::Kind::recorder_instrument),
                                      found_plugin(tp::Kind::several_outputs),
                                      found_plugin(tp::Kind::latent_effect)},
                          .wait = 10s,
                          .loading = PluginLoading::blocking});
        (void)project.create_midi_clip(track, 0);
    }
    void add_note(int pitch, Tick start, Tick length)
    {
        project.add_midi_note(project.clip_at(track, 0), note(pitch, start, length));
    }
    DeviceId add_stack()
    {
        return project.add_device(track, StackDevice::of(StackRole::instrument));
    }
    // A Layer with that Device.
    LayerId add_layer(DeviceId stack, Device device)
    {
        const LayerId layer = project.add_layer(track, stack);
        (void)project.add_device_to_layer(layer, std::move(device));
        return layer;
    }
    void launch()
    {
        engine.update(project);
        REQUIRE(engine.launch_clip(track, project.track(track).slots.front().clip.midi()->id));
    }
    void run(std::size_t frames)
    {
        const RenderedChannels more = renderer.render(frames);
        for (std::size_t n = 0; n < heard.size(); ++n) {
            heard[n].insert(heard[n].end(), more[n].begin(), more[n].end());
        }
    }
    // What each instance of the recorder instrument was told, by the order they were made
    // in, on frames since it was first given a block.
    [[nodiscard]] std::map<std::int64_t, std::vector<Event>> told() const
    {
        std::map<std::int64_t, std::vector<Event>> events;
        for (const tp::LoggedEvent& event : tp::read_recorder_log(log.path())) {
            if (event.kind == "open"
                && event.text("plugin")
                       == tp::spec_for(tp::Kind::recorder_instrument).clap_id) {
                events[event.integer("instance")];
            }
            if (event.kind == "note_on" || event.kind == "note_off") {
                events[event.integer("instance")].emplace_back(
                    event.integer("block") * static_cast<std::int64_t>(block)
                        + event.integer("offset"),
                    event.kind == "note_on", event.integer("key"));
            }
        }
        return events;
    }
};

float loudest(const std::vector<float>& samples)
{
    float most = 0.0f;
    for (const float sample : samples) {
        most = std::max(most, std::abs(sample));
    }
    return most;
}

} // namespace

TEST_CASE("A chord plays the Instruments of every Layer on the same sample",
          "[engine][STK-1][PLG-24][RT-1][test_plugins][TEST-5]")
{
    // At a frame inside a block: 100 frames in.
    constexpr Tick start = 336;
    const auto play = [&](Song& song) {
        for (const int pitch : {60, 64, 67}) {
            song.add_note(pitch, start, quarter / 4);
        }
        song.launch();
        song.run(9600);
        CHECK(problems_of(song.engine).empty());
    };
    Song one;
    (void)one.project.add_device(one.track, plugin(tp::Kind::recorder_instrument));
    play(one);
    REQUIRE(loudest(one.heard[0]) > 0.01f);
    REQUIRE(one.told().size() == 1);
    const std::vector<Event> chord = one.told().begin()->second;
    REQUIRE(chord.size() == 6);
    CHECK(std::get<0>(chord[0]) == 100);
    CHECK(std::get<0>(chord[2]) == 100);

    // Three: one of them in a Stack in a Layer.
    Song song;
    const DeviceId stack = song.add_stack();
    (void)song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    (void)song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const LayerId nested = song.add_layer(stack, StackDevice::of(StackRole::instrument));
    (void)song.add_layer(id_of(song.project.layer(nested)->devices.front()),
                         plugin(tp::Kind::recorder_instrument));
    // A Layer without an Instrument is silent (STK-5).
    (void)song.add_layer(stack, EffectDevice::of(EffectKind::utility));
    play(song);
    const auto told = song.told();
    REQUIRE(told.size() == 3);
    for (const auto& [instance, events] : told) {
        CAPTURE(instance);
        CHECK(events == chord);
    }
    bool sums = true;
    for (std::size_t n = 0; n < song.heard[0].size(); ++n) {
        sums = sums && std::abs(song.heard[0][n] - 3.0f * one.heard[0][n]) < 1.0e-6f;
    }
    CHECK(sums);
}

TEST_CASE("A pitch and gate device plays in a Layer beside an Instrument",
          "[engine][STK-1][CV-10][test_plugins][TEST-5]")
{
    Song song;
    const DeviceId stack = song.add_stack();
    PitchGateDevice voltages;
    voltages.voices.front() = {.pitch = "Pitch", .gate = "Gate"};
    (void)song.add_layer(stack, voltages);
    (void)song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    song.add_note(72, 0, quarter);
    song.launch();
    song.run(4800);

    CHECK(song.told().begin()->second == std::vector<Event>{{0, true, 72}});
    CHECK(loudest(song.heard[0]) > 0.01f);
    CHECK(song.heard[2].back() == 0.1f); // 1 V of 10 V
    CHECK(song.heard[3].back() == 0.5f);
}

TEST_CASE("Another track's notes play the Instrument of every Layer",
          "[engine][STK-1][TRK-26][test_plugins][TEST-5]")
{
    Song song;
    const DeviceId stack = song.add_stack();
    (void)song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    (void)song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const TrackId other = song.project.add_midi_track("Other");
    song.project.set_track_midi_output(other, MidiOutputTarget::to_track(song.track, 1));
    const ClipId clip = song.project.create_midi_clip(other, 0).id;
    song.project.add_midi_note(song.project.clip_at(other, 0), note(60, 0, 2 * quarter));
    song.add_note(60, 0, quarter);
    song.launch();
    REQUIRE(song.engine.launch_clip(other, clip));
    song.run(48000 + 64);

    // A pitch they share sounds once more for the second, and ends with the last.
    for (const auto& [instance, events] : song.told()) {
        CAPTURE(instance);
        REQUIRE_FALSE(events.empty());
        CHECK(events.front() == Event{0, true, 60});
        CHECK(events.back() == Event{48000, false, 60});
        CHECK(std::ranges::count_if(events, [](const Event& event) { return std::get<1>(event); })
              == 2);
    }
    CHECK(song.told().size() == 2);
}

TEST_CASE("Turning Devices into a Stack and back changes neither sound nor notes",
          "[engine][STK-2][RT-2][PLG-60][TRK-24][test_plugins][TEST-5]")
{
    enum class Edit { none, with_instrument, instrument_alone, effects };
    const Edit edit = GENERATE(Edit::with_instrument, Edit::instrument_alone, Edit::effects);
    CAPTURE(static_cast<int>(edit));

    // Effects stacked with the Instrument are part of the Stack that stands in its place, so
    // the sound before the effects then has them: that alone is another.
    const bool takes_dry = edit != Edit::with_instrument;
    const auto play = [takes_dry](Edit how) {
        Song song;
        Project& project = song.project;
        const DeviceId instrument =
            project.add_device(song.track, plugin(tp::Kind::several_outputs));
        // An effect that remembers, one in the Sandbox that is late, and one that moves.
        const DeviceId delay = project.add_device(song.track, EffectDevice::of(EffectKind::delay));
        const DeviceId late = project.add_device(song.track, plugin(tp::Kind::latent_effect));
        const DeviceId last = project.add_device(song.track, EffectDevice::of(EffectKind::utility));
        const ModulatorId lfo = project.add_lfo();
        (void)project.add_offset(lfo, EffectSettingDestination{last, UtilitySetting::gain}, 0.25);
        (void)project.add_offset(lfo, PluginParameterDestination{late, tp::param_gain}, 0.1);
        // One track takes a further output of the Instrument, one its sound before the
        // effects.
        const TrackId further = project.add_audio_track("Further");
        project.set_track_input(further, song.track,
                                PluginOutput{.device = instrument, .number = 1});
        if (takes_dry) {
            const TrackId dry = project.add_audio_track("Dry");
            project.set_track_input(dry, song.track, TapPoint::before_effects);
            project.set_track_volume(dry, -7.0);
        }
        song.add_note(60, 0, 4 * quarter);
        song.launch();
        song.run(9600);
        DeviceId stack{};
        switch (how) {
        case Edit::none: break;
        case Edit::with_instrument:
            stack = project.stack_devices(song.track, instrument, late);
            break;
        case Edit::instrument_alone:
            stack = project.stack_devices(song.track, instrument, instrument);
            break;
        case Edit::effects: stack = project.stack_devices(song.track, delay, last); break;
        }
        song.engine.update(project);
        song.run(9600);
        if (how != Edit::none) {
            project.unstack(song.track, stack);
        }
        song.engine.update(project);
        song.run(9600);
        CHECK(problems_of(song.engine).empty());
        return song.heard;
    };
    const RenderedChannels plain = play(Edit::none);
    REQUIRE(loudest(plain[0]) > 0.01f);
    const RenderedChannels stacked = play(edit);
    CHECK(std::ranges::equal(stacked[0], plain[0]));
    CHECK(std::ranges::equal(stacked[1], plain[1]));
}

TEST_CASE("A note ends in the Layer it started in, whatever is added or taken away",
          "[engine][STK-1][STK-5][MID-11][RT-2][test_plugins][TEST-5]")
{
    Song song;
    const DeviceId instrument =
        song.project.add_device(song.track, plugin(tp::Kind::recorder_instrument));
    song.add_note(60, 0, quarter);
    song.add_note(62, 2 * quarter, quarter);
    song.launch();
    song.run(6400);
    const DeviceId stack = song.project.stack_devices(song.track, instrument, instrument);
    song.engine.update(song.project);
    song.run(6400);
    (void)song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    song.engine.update(song.project);
    song.run(80000 - 12800);

    // The second came while the first note sounded: it plays from the next on. Its frames
    // count from when it came.
    const std::map<std::int64_t, std::vector<Event>> told = song.told();
    REQUIRE(told.size() == 2);
    CHECK(told.begin()->second
          == std::vector<Event>{{0, true, 60}, {24000, false, 60}, {48000, true, 62},
                                {72000, false, 62}});
    CHECK(told.rbegin()->second
          == std::vector<Event>{{48000 - 12800, true, 62}, {72000 - 12800, false, 62}});
}

TEST_CASE("Each note reaches just the Layers whose zones it is in, with the faded velocity",
          "[engine][STK-20][STK-21][CV-10][test_plugins][TEST-5]")
{
    Song song;
    const DeviceId stack = song.add_stack();
    const LayerId low = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const LayerId high = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    PitchGateDevice voltages;
    voltages.voices.front() = {.pitch = "Pitch", .gate = "Gate"};
    const LayerId cv = song.add_layer(stack, voltages);
    song.project.set_layer_zones(low, {.keys = {.low = 0, .high = 60, .fade_high = 12}});
    song.project.set_layer_zones(high, {.keys = {.low = 54, .high = 127}});
    song.project.set_layer_zones(cv, {.keys = {.low = 72, .high = 72}});
    // Under both, in both, over the first.
    song.add_note(40, 0, quarter);
    song.add_note(57, quarter, quarter);
    song.add_note(72, 2 * quarter, quarter);
    song.launch();
    song.run(48000);
    CHECK(loudest(song.heard[3]) == 0.0f); // the gate
    song.run(48000);
    CHECK(loudest(song.heard[3]) == 0.5f);
    CHECK(problems_of(song.engine).empty());

    const auto told = song.told();
    REQUIRE(told.size() == 2);
    CHECK(told.begin()->second
          == std::vector<Event>{{0, true, 40}, {24000, false, 40}, {24000, true, 57},
                                {48000, false, 57}});
    CHECK(told.rbegin()->second
          == std::vector<Event>{{24000, true, 57}, {48000, false, 57}, {48000, true, 72},
                                {72000, false, 72}});
    std::map<std::int64_t, std::vector<long>> velocities;
    for (const tp::LoggedEvent& event : tp::read_recorder_log(song.log.path())) {
        if (event.kind == "note_on") {
            velocities[event.integer("instance")].push_back(
                std::lround(event.real("velocity") * 127.0));
        }
    }
    CHECK(velocities.begin()->second == std::vector<long>{100, 26}); // 3 of 12 keys up
    CHECK(velocities.rbegin()->second == std::vector<long>{100, 100});
}

TEST_CASE("A note ends in the Layer it went to, also after its zones changed",
          "[engine][STK-23][RT-2][test_plugins][TEST-5]")
{
    Song song;
    const DeviceId stack = song.add_stack();
    const LayerId first = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const LayerId second = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const NoteZones below{.keys = {.low = 0, .high = 63}};
    const NoteZones above{.keys = {.low = 64, .high = 127}};
    song.project.set_layer_zones(first, below);
    song.project.set_layer_zones(second, above);
    song.add_note(60, 0, quarter);
    song.add_note(60, 2 * quarter, quarter);
    song.launch();
    song.run(6400);
    song.project.set_layer_zones(first, above);
    song.project.set_layer_zones(second, below);
    song.engine.update(song.project);
    song.run(80000 - 6400);

    const auto told = song.told();
    REQUIRE(told.size() == 2);
    CHECK(told.begin()->second == std::vector<Event>{{0, true, 60}, {24000, false, 60}});
    CHECK(told.rbegin()->second == std::vector<Event>{{48000, true, 60}, {72000, false, 60}});
}

TEST_CASE("The Layer Selector decides on each note's own frame which Layers it goes to",
          "[engine][STK-22][STK-23][SEQ-1][CV-10][test_plugins][TEST-5]")
{
    // A Range mapping of a square LFO in time with the notes: in each half note the selector
    // is at the top for a quarter, and then at the bottom.
    Song song;
    const DeviceId stack = song.add_stack();
    const LayerId low = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const LayerId high = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    PitchGateDevice voltages;
    voltages.voices.front() = {.pitch = "Pitch", .gate = "Gate"};
    const LayerId cv = song.add_layer(stack, voltages);
    song.project.set_layer_selector_zone(low, {.low = 0, .high = 63});
    song.project.set_layer_selector_zone(high, {.low = 64, .high = 127});
    song.project.set_layer_selector_zone(cv, {.low = 64, .high = 127});
    const ModulatorId lfo = song.project.add_lfo(song.track);
    Lfo settings;
    settings.waveform = LfoWaveform::square;
    settings.synced = true;
    settings.cycle = {.bars = 0, .note = 2};
    song.project.set_lfo(lfo, settings);
    const AmountId amount = song.project.add_offset(lfo, LayerSelectorDestination{stack}, 1.0);
    song.project.set_amount_range(amount, 0.0, 127.0);
    // Each on the very sample the selector moves on; the first plays on past it.
    song.add_note(60, 0, 3 * quarter / 2);
    song.add_note(62, quarter, quarter / 2);
    song.add_note(64, 2 * quarter, quarter / 2);
    song.launch();
    song.run(76800);
    CHECK(problems_of(song.engine).empty());

    const auto told = song.told();
    REQUIRE(told.size() == 2);
    CHECK(told.begin()->second == std::vector<Event>{{24000, true, 62}, {36000, false, 62}});
    CHECK(told.rbegin()->second
          == std::vector<Event>{{0, true, 60}, {36000, false, 60}, {48000, true, 64},
                                {60000, false, 64}});
    // The voice holds the first note to its end, and starts none with the second.
    const auto gate_at = [&](std::size_t frame) { return song.heard[3][frame]; };
    CHECK(gate_at(100) == 0.5f);
    CHECK(gate_at(24000) == 0.5f);
    CHECK(gate_at(35999) == 0.5f);
    CHECK(gate_at(36000) == 0.0f);
    CHECK(gate_at(47999) == 0.0f);
    CHECK(gate_at(48000) == 0.5f);
    CHECK(song.heard[2][47999] == 0.0f); // the pitch of the first note, C4
}

TEST_CASE("A Layer with a plugin rests once the selector has closed it and it is silent",
          "[engine][STK-23][STK-25][test_plugins][TEST-5]")
{
    Song song;
    const DeviceId stack = song.add_stack();
    const LayerId one = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const LayerId other = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    song.project.set_layer_selector_zone(one, {.low = 0, .high = 0});
    song.project.set_layer_selector_zone(other, {.low = 1, .high = 1});
    // The note is held past the change. The clip plays it again every 2 s: for the other
    // Layer, until the first is open again at 8 s.
    song.add_note(60, 0, 4 * quarter);
    song.launch();
    song.run(48000);
    const auto select = [&](int value) {
        song.project.set_device(song.track, stack, &StackDevice::selector, value);
        song.engine.update_mixer(song.project);
    };
    select(1);
    song.run(7 * 48000);
    select(0);
    song.run(24000);
    CHECK(problems_of(song.engine).empty());

    const auto told = song.told();
    REQUIRE(told.size() == 2);
    const std::vector<Event>& events = told.begin()->second;
    REQUIRE(events.size() == 3);
    CHECK(events[0] == Event{0, true, 60});
    CHECK(events[1] == Event{96000, false, 60});
    // The plugin counts the blocks it is given. After the note, 5 s of silence; the second
    // that it then rested is missing.
    CHECK(std::get<1>(events[2]));
    CHECK(std::abs(std::get<0>(events[2]) - 7 * 48000) <= 960);
    // The other was given every block.
    CHECK(told.rbegin()->second.front() == Event{96000, true, 60});
    CHECK(told.rbegin()->second.back() == Event{8 * 48000, false, 60});
}

TEST_CASE("Each Layer's plugin gets a Stack's per-voice modulation of just its own notes",
          "[engine][VOX-1][VOX-3][VOX-9][STK-20][test_plugins][TEST-5][TEST-8]")
{
    Song song;
    const DeviceId stack = song.add_stack();
    const LayerId low = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const LayerId high = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    song.project.set_layer_zones(low, {.keys = {.low = 0, .high = 60}});
    song.project.set_layer_zones(high, {.keys = {.low = 54, .high = 127}});
    // Rises in a straight line for half a second, for each note from its own start.
    const ModulatorId envelope = song.project.add_envelope(stack);
    Modulator changed = song.project.modulator(envelope);
    REQUIRE(changed.per_voice);
    changed.kind = Envelope{.attack_s = 0.5, .attack_curve = 0.0};
    song.project.set_modulator(changed);
    for (const LayerId layer : {low, high}) {
        const DeviceId device = id_of(song.project.layer(layer)->devices.front());
        (void)song.project.add_offset(
            envelope, PluginParameterDestination{device, tp::param_tone}, 0.4);
    }
    // Under both zones, in both, and over the first, all held together.
    song.add_note(40, 0, quarter);
    song.add_note(57, quarter / 4, quarter);
    song.add_note(72, quarter / 2, quarter);
    song.launch();
    song.run(24000);
    CHECK(problems_of(song.engine).empty());

    struct Note {
        std::int64_t start = 0;
        std::int64_t key = 0;
        std::size_t sent = 0;
    };
    std::map<std::int64_t, std::map<std::int64_t, Note>> instances; // by note id
    for (const tp::LoggedEvent& event : tp::read_recorder_log(song.log.path())) {
        if (event.kind != "note_on" && event.kind != "param_mod") {
            continue;
        }
        const std::int64_t frame =
            event.integer("block") * static_cast<std::int64_t>(block) + event.integer("offset");
        const std::int64_t id = event.integer("note_id");
        auto& notes = instances[event.integer("instance")];
        if (event.kind == "note_on") {
            notes[id] = {.start = frame, .key = event.integer("key")};
        } else if (id >= 0) {
            // Never for a note that this one does not play.
            REQUIRE(notes.contains(id));
            Note& note = notes[id];
            CHECK(note.key == event.integer("key"));
            const double risen = static_cast<double>(frame - note.start) / 24000.0;
            CHECK(std::abs(event.real("amount") - 0.4 * risen) < 1.0e-3);
            ++note.sent;
        }
    }
    REQUIRE(instances.size() == 2);
    const auto keys = [](const std::map<std::int64_t, Note>& notes) {
        std::vector<std::int64_t> played;
        for (const auto& [id, note] : notes) {
            CHECK(note.sent > 100);
            played.push_back(note.key);
        }
        std::ranges::sort(played);
        return played;
    };
    CHECK(keys(instances.begin()->second) == std::vector<std::int64_t>{40, 57});
    CHECK(keys(instances.rbegin()->second) == std::vector<std::int64_t>{57, 72});
}

TEST_CASE("A Layer plays the notes of a cable, chords and all, and those that CV makes",
          "[engine][TOOL-49][TOOL-51][STK-1][test_plugins][TEST-5]")
{
    Song song;
    const DeviceId stack = song.add_stack();
    song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const LayerId cabled = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    // It is in the Stack of a track without notes; what it hears comes from another.
    const TrackId other = song.project.add_midi_track("Other");
    const ClipId chord = song.project.create_midi_clip(other, 0).id;
    for (const int pitch : {60, 64, 67}) {
        song.project.add_midi_note(song.project.clip_at(other, 0),
                                   note(pitch, quarter / 4, quarter / 4));
    }
    const bool by_cv = GENERATE(false, true);
    CAPTURE(by_cv);
    if (by_cv) {
        for (const auto& [value, jack] : {std::pair(NoteValue::pitch, NotesJack::pitch),
                                          std::pair(NoteValue::gate, NotesJack::gate)}) {
            song.project.add_offset(NoteValueSource{.track = other, .value = value},
                                    NotesJackDestination{.to = cabled, .jack = jack}, 1.0);
        }
    } else {
        song.project.add_notes_cable(other, cabled);
    }
    song.engine.update(song.project);
    REQUIRE(song.engine.launch_clip(other, chord));
    song.run(24'000);
    const auto told = song.told();
    REQUIRE(told.size() == 2);
    CHECK(told.at(0).empty()); // only the Layer that the cable goes to
    std::vector<Event> expected;
    for (const int pitch : {60, 64, 67}) {
        if (!by_cv) {
            expected.emplace_back(6000, true, pitch);
        }
    }
    for (const int pitch : {60, 64, 67}) {
        if (!by_cv) {
            expected.emplace_back(12'000, false, pitch);
        }
    }
    if (by_cv) { // one voice: the last of them
        REQUIRE_FALSE(told.at(1).empty());
        CHECK(told.at(1).front() == Event{6000, true, std::get<2>(told.at(1).front())});
        CHECK(told.at(1).back() == Event{12'000, false, 67});
    } else {
        std::vector<Event> heard = told.at(1);
        std::ranges::sort(heard);
        std::ranges::sort(expected);
        CHECK(heard == expected);
    }
}

TEST_CASE("A note ends in its Layer when the cable is taken out",
          "[engine][TOOL-49][MID-11][RT-2][test_plugins][TEST-5]")
{
    Song song;
    const DeviceId stack = song.add_stack();
    const LayerId layer = song.add_layer(stack, plugin(tp::Kind::recorder_instrument));
    const TrackId other = song.project.add_midi_track("Other");
    const ClipId clip = song.project.create_midi_clip(other, 0).id;
    song.project.add_midi_note(song.project.clip_at(other, 0), note(60, 0, 4 * quarter));
    const NotesCableId cable = song.project.add_notes_cable(other, layer);
    song.engine.update(song.project);
    REQUIRE(song.engine.launch_clip(other, clip));
    song.run(6400);
    song.project.remove_notes_cable(cable);
    song.engine.update(song.project);
    song.run(6400);
    const std::vector<Event> told = song.told().at(0);
    REQUIRE(told.size() == 2);
    CHECK(told.front() == Event{0, true, 60});
    CHECK_FALSE(std::get<1>(told.back()));
    CHECK(std::get<0>(told.back()) <= 6400 + 512);
}
