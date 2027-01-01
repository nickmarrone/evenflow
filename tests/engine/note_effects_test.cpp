// SPDX-License-Identifier: AGPL-3.0-or-later

// MIDI effects on lists of notes, without a track (MFX-1, MFX-2, MFX-3, LEN-1).

#include "note_effect_player.hpp"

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
using namespace evenflow::test;

namespace {

using L = NoteLengthSetting;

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

TEST_CASE("The expression of a key goes to every note that is made from it", "[engine][MFX-5]")
{
    using Kind = NoteExpressionKind;
    const auto press = [](std::uint32_t frame, std::uint8_t pitch) {
        return LiveMidiEvent{.frame = frame, .message = MidiMessage::note_on(0, pitch, 100)};
    };
    const auto express = [](std::uint32_t frame, std::uint8_t pitch, double value) {
        return LiveMidiEvent{.frame = frame,
                             .message = MidiMessage::note_expression(
                                 0, {.kind = Kind::pressure, .pitch = pitch, .value = value})};
    };
    SECTION("all notes of a chord at once, and no other key's")
    {
        Player player;
        EffectDevice chord = device_of(EffectKind::chord);
        using S = ChordSetting;
        chord.values[S::of_note(0, S::note_on)] = 1.0;
        chord.values[S::of_note(0, S::note_interval)] = 7.0;
        player.add(chord);
        player.run({press(0, 60), press(0, 72), express(100, 60, 0.5)});
        REQUIRE(player.heard.size() == 4);
        REQUIRE(player.told.size() == 2);
        CHECK(player.told[0]
              == std::pair{std::uint64_t{100},
                           NoteExpression{.kind = Kind::pressure, .pitch = 60, .value = 0.5}});
        CHECK(player.told[1].second.pitch == 67);
    }
    SECTION("those that start later too, until the key goes down again")
    {
        Player player;
        EffectDevice arp = device_of(EffectKind::arpeggiator);
        player.add(arp);
        player.run({press(0, 60), express(100, 60, 0.5)});
        player.play({}, 2 * quarter);
        const auto starts = std::ranges::count_if(
            player.heard, [](const NoteEvent& event) { return event.velocity != 0; });
        REQUIRE(starts > 2);
        // The first was told of it as it sounded, each of the others as it started.
        CHECK(static_cast<std::ptrdiff_t>(player.told.size()) == starts);
        player.told.clear();
        player.run({{.frame = 0, .message = MidiMessage::note_off(0, 60)}, press(1, 60)});
        player.play({}, 4 * quarter);
        CHECK(player.told.empty());
    }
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
