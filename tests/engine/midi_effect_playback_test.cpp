// SPDX-License-Identifier: AGPL-3.0-or-later

// MIDI effects on tracks and in Layers, as the notes leave (MFX-1 to MFX-4, MFX-6). What one
// makes of a list of notes is in note_effects_test.cpp. The loopback device records what each
// track sends (TEST-2).

#include "note_event.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstdint>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::NoteEvent;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;
using evenflow::test::set_outputs;

namespace {

using Notes = std::vector<NoteEvent>;
using L = NoteLengthSetting;

constexpr std::uint32_t block_frames = 64;
constexpr std::uint64_t delay = block_frames; // of notes that come in (SYNC-6)

EffectDevice lasting(double milliseconds)
{
    EffectDevice device = EffectDevice::of(EffectKind::note_length);
    device.values[L::unit] = L::by_time;
    device.values[L::milliseconds] = milliseconds;
    return device;
}

EffectDevice gear(const std::string& port)
{
    EffectDevice device = EffectDevice::of(EffectKind::hardware_instrument);
    device.cables.midi_port = port;
    return device;
}

// MIDI Tracks "A" and "B". "A" plays what comes in, to a port; so does "B".
struct Rig {
    Rig()
        : device(engine, AudioFormat{.sample_rate = 48'000.0,
                                     .max_block_frames = block_frames,
                                     .input_channels = 0,
                                     .output_channels = 4,
                                     .midi_output_ports = 3,
                                     .midi_input_ports = 1})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_track_midi_output(a, MidiOutputTarget{.port = "Out A", .channel = 1});
        project.set_track_midi_output(b, MidiOutputTarget{.port = "Out B", .channel = 1});
        project.set_track_midi_input(b, MidiInputSource{.monitor = InputMonitor::off});
        project.set_track_midi_input(a,
                                     MidiInputSource{.port = "Keys", .monitor = InputMonitor::on});
        set_outputs(engine, {}, {{"Gate", 2, 10.0}}, {});
        set_midi_outputs(engine, {{"Out A"}, {"Out B"}, {"Out C"}});
        set_midi_inputs(engine, {{.name = "Keys"}});
    }
    ~Rig() { device.stop(); }

    // An Instrument Stack on "A" with a Layer for each port, which has gear on it.
    std::vector<LayerId> stack(const std::vector<std::string>& ports)
    {
        StackDevice made = StackDevice::of(StackRole::instrument);
        for (const std::string& port : ports) {
            Layer layer;
            layer.name = port;
            const Device on_port = gear(port); // by name: GCC 14 is wrong about it as a temporary
            layer.devices.push_back(on_port);
            made.layers.push_back(std::move(layer));
        }
        stack_id = project.add_device(a, made);
        std::vector<LayerId> layers;
        for (const Layer& layer : project.track(a).device<StackDevice>(stack_id)->layers) {
            layers.push_back(layer.id);
        }
        return layers;
    }
    ClipId clip_on(TrackId track, const std::vector<MidiNote>& notes)
    {
        const ClipId clip = project.create_midi_clip(track, 0).id;
        for (const MidiNote& note : notes) {
            project.add_midi_note(clip, note);
        }
        return clip;
    }
    void press(std::uint64_t frame, std::uint8_t pitch, std::uint8_t velocity = 100)
    {
        device.send_midi(0, frame, MidiMessage::note_on(0, pitch, velocity));
    }
    void release(std::uint64_t frame, std::uint8_t pitch)
    {
        device.send_midi(0, frame, MidiMessage::note_off(0, pitch));
    }
    void run(std::size_t frames)
    {
        for (std::size_t ran = 0; ran < frames; ran += block_frames) {
            device.step(block_frames);
        }
    }
    [[nodiscard]] Notes heard(std::uint32_t output) const
    {
        Notes events;
        for (const auto& event : device.midi_events(output)) {
            const MidiMessage& m = event.message;
            if (m.is_note_on() || m.is_note_off()) {
                events.push_back(
                    NoteEvent{event.frame, m.data1, m.is_note_on() ? m.data2 : std::uint8_t{0}});
            }
        }
        return events;
    }
    // How many notes hang there.
    [[nodiscard]] std::size_t hanging(std::uint32_t output) const
    {
        std::map<std::uint8_t, int> sounding;
        for (const NoteEvent& event : heard(output)) {
            int& count = sounding[event.pitch];
            count += event.velocity != 0 ? 1 : -1;
            CHECK((count == 0 || count == 1));
        }
        return static_cast<std::size_t>(std::ranges::count_if(
            sounding, [](const auto& each) { return each.second != 0; }));
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId a = project.add_midi_track("A");
    TrackId b = project.add_midi_track("B");
    DeviceId stack_id{};
    Engine engine;
    LoopbackDevice device;
};

} // namespace

TEST_CASE("A MIDI effect changes what a track sends to its port", "[engine][MFX-1][LEN-1]")
{
    Rig rig;
    rig.project.add_device(rig.a, lasting(10.0));
    rig.engine.update(rig.project);
    rig.device.start();
    rig.press(3, 60);
    rig.release(64, 60);
    rig.press(1000, 62, 50);
    rig.release(9000, 62);
    rig.run(12000);
    CHECK(rig.heard(0)
          == Notes{{3 + delay, 60, 100},
                   {483 + delay, 60, 0},
                   {1000 + delay, 62, 50},
                   {1480 + delay, 62, 0}});
}

TEST_CASE("A clip's notes are known before they end, so they can be made shorter",
          "[engine][MFX-1][LEN-1]")
{
    Rig rig;
    EffectDevice half = EffectDevice::of(EffectKind::note_length);
    half.values[L::unit] = L::by_share;
    half.values[L::share] = 50.0;
    rig.project.add_device(rig.a, half);
    const ClipId clip = rig.clip_on(
        rig.a, {{.pitch = 60, .start = 0, .length = ticks_per_quarter_note, .velocity = 90}});
    rig.engine.update(rig.project);
    rig.device.start();
    REQUIRE(rig.engine.launch_clip(rig.a, clip));
    rig.run(30000);
    const Notes heard = rig.heard(0);
    REQUIRE(heard.size() == 2);
    CHECK(heard[1].frame - heard[0].frame == 12000);
}

TEST_CASE("Turning a MIDI effect's knob is heard from the next note on", "[engine][MFX-4]")
{
    Rig rig;
    const DeviceId effect = rig.project.add_device(rig.a, lasting(10.0));
    rig.engine.update(rig.project);
    rig.device.start();
    rig.press(0, 60);
    rig.run(1024);
    rig.project.set_effect_setting(rig.a, effect, L::milliseconds, 20.0);
    rig.engine.update_mixer(rig.project);
    rig.press(1024, 62);
    rig.run(4096);
    const Notes heard = rig.heard(0);
    REQUIRE(heard.size() == 4);
    CHECK(heard[1].frame - heard[0].frame == 480);
    CHECK(heard[3].frame - heard[2].frame == 960);
}

TEST_CASE("A Layer's MIDI effects change what its own Instrument plays", "[engine][MFX-1]")
{
    Rig rig;
    const std::vector<LayerId> layers = rig.stack({"Out A", "Out B"});
    rig.project.add_device_to_layer(layers[0], lasting(10.0));
    const Notes own{{delay, 60, 100}, {5000 + delay, 60, 0}};
    const Notes made{{delay, 60, 100}, {480 + delay, 60, 0}};
    SECTION("and not that of the others")
    {
        rig.engine.update(rig.project);
        rig.device.start();
        rig.press(0, 60);
        rig.release(5000, 60);
        rig.run(8000);
        CHECK(rig.heard(0) == made);
        CHECK(rig.heard(1) == own);
    }
    SECTION("past its zone")
    {
        rig.project.set_layer_zones(layers[0], NoteZones{.keys = {.low = 61, .high = 127}});
        rig.engine.update(rig.project);
        rig.device.start();
        rig.press(0, 60);
        rig.press(0, 64);
        rig.release(5000, 60);
        rig.release(5000, 64);
        rig.run(8000);
        CHECK(rig.heard(0) == Notes{{delay, 64, 100}, {480 + delay, 64, 0}});
    }
    SECTION("also of notes that come there by a cable")
    {
        rig.project.set_track_midi_input(rig.a, MidiInputSource{.monitor = InputMonitor::off});
        rig.project.set_track_midi_input(
            rig.b, MidiInputSource{.port = "Keys", .monitor = InputMonitor::on});
        rig.project.set_track_midi_output(rig.b, std::nullopt);
        rig.project.add_notes_cable(rig.b, layers[0]);
        rig.engine.update(rig.project);
        rig.device.start();
        rig.press(0, 60);
        rig.release(5000, 60);
        rig.run(8000);
        CHECK(rig.heard(0) == made);
        CHECK(rig.heard(1).empty());
    }
}

TEST_CASE("A track takes another's notes before or after its MIDI effects", "[engine][MFX-6]")
{
    const bool before = GENERATE(false, true);
    CAPTURE(before);
    Rig rig;
    rig.project.add_device(rig.a, lasting(10.0));
    rig.project.set_track_midi_input(rig.b,
                                     MidiInputSource{.track = rig.a, .before_effects = before});
    rig.engine.update(rig.project);
    rig.device.start();
    rig.press(0, 60);
    rig.release(5000, 60);
    rig.run(8000);
    CHECK(rig.heard(0) == Notes{{delay, 60, 100}, {480 + delay, 60, 0}});
    CHECK(rig.heard(1)
          == Notes{{delay, 60, 100}, {(before ? 5000 : 480) + delay, 60, 0}});
}

TEST_CASE("A MIDI effect that comes or goes under a held note leaves none hanging",
          "[engine][MFX-2]")
{
    Rig rig;
    const bool in_layer = GENERATE(false, true);
    CAPTURE(in_layer);
    const auto layers = in_layer ? rig.stack({"Out A", "Out B"}) : std::vector<LayerId>{};
    const auto add = [&](EffectDevice device) {
        return in_layer ? rig.project.add_device_to_layer(layers[0], device)
                        : rig.project.add_device(rig.a, device);
    };
    rig.engine.update(rig.project);
    rig.device.start();
    rig.press(0, 60);
    rig.run(1024);
    const DeviceId effect = add(lasting(10000.0));
    rig.engine.update(rig.project);
    rig.run(1024);
    rig.press(2048, 62);
    rig.release(2100, 60);
    rig.release(2200, 62);
    rig.run(1024);
    // The end of the first is the last heard in a Layer, where it plays until its key is up.
    CHECK(std::ranges::count(rig.heard(0), NoteEvent{2048 + delay, 62, 100}) == 1);
    CHECK(rig.hanging(0) == 1);
    rig.project.remove_device(rig.a, effect);
    rig.engine.update(rig.project);
    rig.run(1024);
    CHECK(rig.hanging(0) == 0);
    CHECK(rig.hanging(1) == 0);
}

TEST_CASE("Stopping all sound ends what MIDI effects let go on", "[engine][MFX-2][TR-14]")
{
    Rig rig;
    const auto layers = rig.stack({"Out A", "Out B"});
    rig.project.add_device_to_layer(layers[0], lasting(10000.0));
    rig.project.add_device(rig.a, lasting(5000.0));
    rig.engine.update(rig.project);
    rig.device.start();
    rig.press(0, 60);
    rig.release(10, 60);
    rig.run(1024);
    CHECK(rig.hanging(0) == 1);
    rig.engine.stop_all_sound();
    rig.run(1024);
    CHECK(rig.hanging(0) == 0);
    CHECK(rig.hanging(1) == 0);
}

TEST_CASE("Whatever is played, located, looped, stopped and switched, no note hangs",
          "[engine][MFX-2][acceptance]")
{
    const auto seed = GENERATE(1U, 2U, 3U, 4U);
    CAPTURE(seed);
    std::mt19937 random(seed);
    const auto below = [&random](std::uint32_t most) {
        return std::uniform_int_distribution<std::uint32_t>(0, most - 1)(random);
    };
    Rig rig;
    const std::vector<LayerId> layers = rig.stack({"Out A", "Out B"});
    std::vector<MidiNote> notes;
    for (int n = 0; n < 24; ++n) {
        notes.push_back({.pitch = static_cast<std::uint8_t>(60 + below(6)),
                         .start = below(16) * ticks_per_quarter_note / 4,
                         .length = 1 + below(static_cast<std::uint32_t>(ticks_per_quarter_note)),
                         .velocity = 100});
    }
    const ClipId clip = rig.clip_on(rig.a, notes);
    std::vector<DeviceId> effects;
    const auto add = [&] {
        EffectDevice device = EffectDevice::of(EffectKind::note_length);
        device.values = {static_cast<double>(below(3)), static_cast<double>(below(L::notes)),
                         1.0 + below(3000), 1.0 + below(400), static_cast<double>(below(2))};
        const std::uint32_t where = below(3);
        effects.push_back(where == 0 ? rig.project.add_device(rig.a, device)
                                     : rig.project.add_device_to_layer(layers[where - 1], device));
    };
    add();
    add();
    rig.engine.update(rig.project);
    rig.device.start();
    std::array<bool, 128> held{};
    std::uint64_t now = 0;
    for (int n = 0; n < 600; ++n) {
        const auto pitch = static_cast<std::uint8_t>(58 + below(10));
        held[pitch] = !held[pitch];
        if (held[pitch]) {
            rig.press(now + below(200), pitch);
        } else {
            rig.release(now + below(200), pitch);
        }
        switch (below(12)) {
        case 0:
            add();
            break;
        case 1:
            if (!effects.empty()) {
                const auto at = effects.begin() + below(static_cast<std::uint32_t>(effects.size()));
                rig.project.remove_device(rig.a, *at);
                effects.erase(at);
            }
            break;
        case 2:
        case 3:
            if (!effects.empty()) {
                const DeviceId which = effects[below(static_cast<std::uint32_t>(effects.size()))];
                rig.project.set_device(rig.a, which, &EffectDevice::enabled, below(2) == 0);
            }
            break;
        case 4:
            (void)rig.engine.launch_clip(rig.a, clip);
            break;
        case 5:
            (void)rig.engine.stop_all();
            break;
        case 6:
            (void)rig.engine.transport().play();
            break;
        case 7:
            (void)rig.engine.transport().stop();
            break;
        case 8:
            (void)rig.engine.transport().locate(below(8) * ticks_per_quarter_note);
            break;
        case 9:
            rig.project.set_layer_zones(
                layers[below(2)],
                NoteZones{.keys = {.low = static_cast<std::uint8_t>(58 + below(5)), .high = 127}});
            break;
        default:
            break;
        }
        rig.engine.update(rig.project);
        rig.run(256);
        now += 256;
    }
    (void)rig.engine.transport().stop();
    for (std::uint8_t pitch = 0; pitch < held.size(); ++pitch) {
        if (held[pitch]) {
            rig.release(now, pitch);
        }
    }
    rig.run(20 * 48000);
    CHECK(rig.heard(0).size() > 100);
    CHECK(rig.hanging(0) == 0);
    CHECK(rig.hanging(1) == 0);
}

TEST_CASE("Notes to clip gives what was heard", "[engine][MFX-4]")
{
    Rig rig;
    EffectDevice sixteenth = EffectDevice::of(EffectKind::note_length);
    sixteenth.values[L::unit] = L::by_note;
    sixteenth.values[L::note] = 6.0; // 1/16
    EffectDevice at_release = lasting(100.0);
    at_release.values[L::at_release] = 1.0;
    rig.project.add_device(rig.a, sixteenth);
    rig.project.add_device(rig.a, at_release);
    const ClipId clip = rig.clip_on(
        rig.a, {{.pitch = 60, .start = 0, .length = ticks_per_quarter_note, .velocity = 90},
                {.pitch = 64, .start = 1000, .length = 500, .velocity = 70},
                {.pitch = 60,
                 .start = 2 * ticks_per_quarter_note + 7,
                 .length = ticks_per_quarter_note,
                 .velocity = 80,
                 .repeats = 4}});
    CHECK(rig.project.notes_to_clip(rig.a, 0) == 1);
    const MidiClip& made = *rig.project.track(rig.a).slots[1].clip.midi();
    CHECK(made.id != clip);
    CHECK(made.length == rig.project.track(rig.a).slots[0].clip.midi()->length);
    CHECK(valid_notes(made.notes));
    REQUIRE(made.notes.size() == 6);
    CHECK(made.notes[0].start == ticks_per_quarter_note / 4);
    CHECK(made.notes[0].length == ticks_per_quarter_note / 5); // 100 ms at 120

    // Heard through the effects, and the new clip without them.
    const auto notes_of = [&](ClipId which) {
        rig.engine.update(rig.project);
        rig.device.start();
        const std::size_t before = rig.heard(0).size();
        REQUIRE(rig.engine.launch_clip(rig.a, which));
        rig.run(90'000);
        rig.engine.stop_all_sound();
        rig.run(1024);
        rig.device.stop();
        Notes heard = rig.heard(0);
        heard.erase(heard.begin(), heard.begin() + static_cast<std::ptrdiff_t>(before));
        REQUIRE_FALSE(heard.empty());
        const std::uint64_t first = heard.front().frame;
        for (NoteEvent& event : heard) {
            event.frame -= first;
        }
        return heard;
    };
    const Notes through = notes_of(clip);
    const ClipId second = made.id;
    for (int n = 0; n < 2; ++n) {
        rig.project.remove_device(rig.a, id_of(rig.project.track(rig.a).devices.front()));
    }
    const Notes without = notes_of(second);
    REQUIRE(through.size() == without.size());
    for (std::size_t n = 0; n < through.size(); ++n) {
        CAPTURE(n);
        CHECK(through[n].pitch == without[n].pitch);
        CHECK(through[n].velocity == without[n].velocity);
        const auto apart = static_cast<std::int64_t>(through[n].frame)
                           - static_cast<std::int64_t>(without[n].frame);
        CHECK(std::abs(apart) <= 1);
    }
}

TEST_CASE("Notes to clip needs a MIDI clip and an effect, and makes a Scene if it has to",
          "[engine][MFX-4]")
{
    Rig rig;
    CHECK_THROWS_AS(rig.project.notes_to_clip(rig.a, 0), std::invalid_argument);
    rig.clip_on(rig.a, {{.pitch = 60, .start = 0, .length = 100, .velocity = 90}});
    CHECK_THROWS_AS(rig.project.notes_to_clip(rig.a, 0), std::invalid_argument);
    rig.project.add_device(rig.a, lasting(10.0));
    const std::size_t scenes = rig.project.scenes().size();
    for (std::size_t n = 1; n < scenes; ++n) {
        CHECK(rig.project.notes_to_clip(rig.a, 0) == n);
    }
    CHECK(rig.project.notes_to_clip(rig.a, 0) == scenes);
    CHECK(rig.project.scenes().size() == scenes + 1);
}

TEST_CASE("What goes through a MIDI effect is told, however short", "[engine][UI-162]")
{
    Rig rig;
    EffectDevice chord = EffectDevice::of(EffectKind::chord);
    const DeviceId effect = rig.project.add_device(rig.a, chord);
    CHECK_FALSE(rig.engine.midi_effect_notes(effect));
    rig.engine.update(rig.project);
    rig.device.start();
    rig.run(64);
    CHECK(rig.engine.midi_effect_notes(effect) == MidiEffectNotes{});
    rig.press(100, 60);
    rig.release(110, 60);
    rig.run(1024);
    const auto seen = rig.engine.midi_effect_notes(effect);
    REQUIRE(seen);
    CHECK(seen->in.count() == 1);
    CHECK(seen->in[60]);
    CHECK(seen->out.count() == 3);
    CHECK(seen->out[67]);
    CHECK(rig.engine.midi_effect_notes(effect) == MidiEffectNotes{}); // and then it is over
    rig.press(2000, 62);
    rig.run(1024);
    CHECK(rig.engine.midi_effect_notes(effect)->in[62]);
    CHECK(rig.engine.midi_effect_notes(effect)->in[62]); // for as long as it sounds
}
