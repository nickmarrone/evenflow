// SPDX-License-Identifier: AGPL-3.0-or-later

// MIDI effects on lists of notes, without a track (MFX-1, MFX-2, MFX-3, LEN-1).

#include "../../engine/src/note_effects.hpp"
#include "note_event.hpp"

#include <evenflow/engine/effects.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::NoteEvent;

namespace {

using Notes = std::vector<NoteEvent>;
using L = NoteLengthSetting;

// A quarter note is 24000 frames: 120 BPM at 48 kHz.
constexpr std::uint32_t quarter = 24000;
constexpr std::uint32_t block = 256;

EffectDevice device_of(EffectKind kind, std::uint64_t id = 1)
{
    EffectDevice device = EffectDevice::of(kind);
    device.id = DeviceId{id};
    return device;
}

// Plays notes into MIDI effects, a block at a time, and keeps what they make.
struct Player {
    DestinationValues values;
    NoteEffects effects;
    NoteTime time{.frames = block, .playing = true};
    std::uint64_t at = 0;
    Notes heard{};
    std::array<bool, 128> sounds{};

    void add(const EffectDevice& device) { effects.add(device, values); }

    // `notes` in the order of their frames; `ticks`: how long those are, if that is known.
    void play(const Notes& notes, std::uint64_t until, double ticks = 0.0)
    {
        std::size_t next = 0;
        while (at < until) {
            std::vector<LiveMidiEvent> in;
            for (; next < notes.size() && notes[next].frame < at + block; ++next) {
                const NoteEvent& note = notes[next];
                in.push_back({.frame = static_cast<std::uint32_t>(note.frame - at),
                              .message = note.velocity != 0
                                             ? MidiMessage::note_on(0, note.pitch, note.velocity)
                                             : MidiMessage::note_off(0, note.pitch),
                              .ticks = note.velocity != 0 ? ticks : 0.0});
            }
            run(in);
        }
    }
    void run(const std::vector<LiveMidiEvent>& in)
    {
        if (effects.begins_anew()) { // as what plays them does
            for (std::uint8_t pitch = 0; pitch < sounds.size(); ++pitch) {
                if (std::exchange(sounds[pitch], false)) {
                    heard.push_back({at, pitch, 0});
                }
            }
        }
        std::uint32_t last = 0;
        for (const LiveMidiEvent& event : effects.run(in, time)) {
            const bool on = starts_note(event);
            REQUIRE(event.frame >= last);
            REQUIRE(event.frame < block);
            REQUIRE(sounds[event.message.data1] != on); // each once
            sounds[event.message.data1] = on;
            last = event.frame;
            heard.push_back({at + event.frame, event.message.data1,
                             on ? event.message.data2 : std::uint8_t{0}});
        }
        at += block;
        time.halts = false;
    }
};

EffectDevice length_of(std::size_t unit, std::size_t setting, double value)
{
    EffectDevice device = device_of(EffectKind::note_length);
    device.values[L::unit] = static_cast<double>(unit);
    device.values[setting] = value;
    return device;
}

const Notes long_and_short{{100, 60, 90}, {200, 64, 70}, {300, 64, 0}, {48000, 60, 0}};

} // namespace

TEST_CASE("Note Length gives every note the same length", "[engine][LEN-1][MFX-1][MFX-3]")
{
    Player player;
    SECTION("in notes")
    {
        player.add(length_of(L::by_note, L::note, 6.0)); // 1/16
        player.play(long_and_short, 60000);
        CHECK(player.heard
              == Notes{{100, 60, 90}, {200, 64, 70}, {6100, 60, 0}, {6200, 64, 0}});
    }
    SECTION("in milliseconds")
    {
        player.add(length_of(L::by_time, L::milliseconds, 10.0));
        player.play(long_and_short, 60000);
        CHECK(player.heard == Notes{{100, 60, 90}, {200, 64, 70}, {580, 60, 0}, {680, 64, 0}});
    }
    SECTION("and the longest are four bars")
    {
        player.add(length_of(L::by_note, L::note, static_cast<double>(L::notes - 1)));
        player.play(long_and_short, 17 * quarter);
        CHECK(player.heard
              == Notes{{100, 60, 90}, {200, 64, 70}, {16 * quarter + 100, 60, 0},
                       {16 * quarter + 200, 64, 0}});
    }
}

TEST_CASE("Note Length gives a note a share of its own length", "[engine][LEN-1]")
{
    Player player;
    const Notes note{{100, 60, 90}, {1100, 60, 0}};
    const double ticks = 3360.0;
    SECTION("a clip's note becomes shorter")
    {
        player.add(length_of(L::by_share, L::share, 50.0));
        player.play(note, 5000, ticks);
        CHECK(player.heard == Notes{{100, 60, 90}, {600, 60, 0}});
    }
    SECTION("or longer")
    {
        player.add(length_of(L::by_share, L::share, 200.0));
        player.play(note, 5000, ticks);
        CHECK(player.heard == Notes{{100, 60, 90}, {2100, 60, 0}});
    }
    SECTION("one played live becomes longer")
    {
        player.add(length_of(L::by_share, L::share, 200.0));
        player.play(note, 5000);
        CHECK(player.heard == Notes{{100, 60, 90}, {2100, 60, 0}});
    }
    SECTION("but not shorter, which nobody can know in time")
    {
        player.add(length_of(L::by_share, L::share, 50.0));
        player.play(note, 5000);
        CHECK(player.heard == Notes{{100, 60, 90}, {1100, 60, 0}});
    }
}

TEST_CASE("Note Length starts notes as their keys are let go", "[engine][LEN-1]")
{
    Player player;
    EffectDevice device = length_of(L::by_time, L::milliseconds, 10.0);
    device.values[L::at_release] = 1.0;
    player.add(device);
    player.play(long_and_short, 60000);
    CHECK(player.heard == Notes{{300, 64, 70}, {780, 64, 0}, {48000, 60, 90}, {48480, 60, 0}});
}

TEST_CASE("A pitch played again while its length still runs starts again", "[engine][LEN-1]")
{
    Player player;
    player.add(length_of(L::by_time, L::milliseconds, 100.0));
    player.play({{0, 60, 90}, {100, 60, 0}, {1000, 60, 80}, {1100, 60, 0}}, 20000);
    CHECK(player.heard == Notes{{0, 60, 90}, {1000, 60, 0}, {1000, 60, 80}, {5800, 60, 0}});
}

TEST_CASE("What a MIDI effect let go on does not outlive the transport", "[engine][MFX-2]")
{
    Player player;
    player.add(length_of(L::by_note, L::note, static_cast<double>(L::notes - 1)));
    player.play({{0, 60, 90}, {10, 62, 90}, {100, 60, 0}}, 2 * block);
    player.time.playing = false;
    player.time.halts = true;
    player.run({});
    CHECK(player.heard == Notes{{0, 60, 90}, {10, 62, 90}, {2 * block, 60, 0}});
    CHECK(player.sounds[62]); // whose key is down
}

TEST_CASE("Where a MIDI effect is switched, what is held goes in anew", "[engine][MFX-2][MFX-4]")
{
    EffectDevice device = length_of(L::by_note, L::note, static_cast<double>(L::notes - 1));
    Player before;
    before.add(device);
    before.play({{0, 60, 90}, {10, 62, 80}, {100, 60, 0}}, block);

    device.enabled = false;
    Player after;
    after.add(device);
    after.at = before.at;
    after.sounds = before.sounds;
    after.effects.take_over_from(before.effects);
    after.play({{1000, 62, 0}}, 2000);
    CHECK(after.heard
          == Notes{{block, 60, 0}, {block, 62, 0}, {block, 62, 80}, {1000, 62, 0}});

    // One that stays as it is goes on.
    Player on;
    on.add(device);
    on.at = after.at;
    on.effects.take_over_from(after.effects);
    CHECK_FALSE(on.effects.begins_anew());
}

TEST_CASE("Whatever is played into MIDI effects, no note hangs", "[engine][MFX-2]")
{
    const auto seed = GENERATE(1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U);
    std::mt19937 random(seed);
    const auto below = [&random](std::uint32_t most) {
        return std::uniform_int_distribution<std::uint32_t>(0, most - 1)(random);
    };
    auto player = std::make_unique<Player>();
    std::array<EffectDevice, 2> devices{device_of(EffectKind::note_length, 1),
                                        device_of(EffectKind::note_length, 2)};
    const auto build = [&](Player& to) {
        for (const EffectDevice& device : devices) {
            to.add(device);
        }
    };
    build(*player);
    std::array<bool, 128> held{};
    for (int n = 0; n < 3000; ++n) {
        std::vector<LiveMidiEvent> in;
        for (std::uint32_t frame = below(block); frame < block; frame += 1 + below(block)) {
            const auto pitch = static_cast<std::uint8_t>(60 + below(6));
            held[pitch] = !held[pitch];
            in.push_back({.frame = frame,
                          .message = held[pitch] ? MidiMessage::note_on(0, pitch, 100)
                                                 : MidiMessage::note_off(0, pitch),
                          .ticks = held[pitch] && below(2) == 0 ? below(100000) + 1.0 : 0.0});
        }
        player->time.halts = below(20) == 0;
        player->run(in);
        if (below(10) == 0) { // an edit
            EffectDevice& device = devices[below(2)];
            device.values = {static_cast<double>(below(3)), static_cast<double>(below(L::notes)),
                             1.0 + below(5000), 1.0 + below(400), static_cast<double>(below(2))};
            device.enabled = below(3) != 0;
            auto next = std::make_unique<Player>();
            build(*next);
            next->at = player->at;
            next->sounds = player->sounds;
            next->effects.take_over_from(player->effects);
            player = std::move(next);
        }
    }
    // Let go of every key; what still has its time to sound has it.
    std::vector<LiveMidiEvent> in;
    for (std::uint8_t pitch = 0; pitch < held.size(); ++pitch) {
        if (held[pitch]) {
            in.push_back({.message = MidiMessage::note_off(0, pitch)});
        }
    }
    player->run(in);
    player->play({}, player->at + 40 * quarter);
    CHECK(player->sounds == std::array<bool, 128>{});
}
