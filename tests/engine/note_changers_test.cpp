// SPDX-License-Identifier: AGPL-3.0-or-later

// Chord, Scale, Random and Velocity on lists of notes (CHD-1, SCA-1, NRN-1, NRN-2).

#include "note_effect_player.hpp"

#include <evenflow/engine/scales.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <set>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

using C = ChordSetting;
using S = ScaleSetting;
using R = NoteRandomSetting;
using V = VelocitySetting;

using Values = std::vector<std::pair<std::size_t, double>>;

EffectDevice device_with(EffectKind kind, const Values& settings, std::uint64_t id = 1)
{
    EffectDevice device = device_of(kind, id);
    for (const auto& [setting, value] : settings) {
        device.values[setting] = value;
    }
    return device;
}

Notes made_of(const EffectDevice& device, const Notes& notes, std::uint64_t until = 40000)
{
    Player player;
    player.add(device);
    player.play(notes, until);
    return player.heard;
}

// The place of a scale among the named ones.
double named(std::string_view name)
{
    const auto all = named_scales();
    const auto found = std::ranges::find(all, name, &NamedScale::name);
    REQUIRE(found != all.end());
    return static_cast<double>(found - all.begin());
}

// One after the other, each a hundred frames long.
Notes run_of(const std::vector<int>& pitches, std::uint8_t velocity = 100)
{
    Notes all;
    std::uint64_t at = 0;
    for (const int pitch : pitches) {
        all.push_back({at, static_cast<std::uint8_t>(pitch), velocity});
        all.push_back({at + 100, static_cast<std::uint8_t>(pitch), 0});
        at += 200;
    }
    return all;
}
std::vector<int> pitches_of(const Notes& notes)
{
    std::vector<int> all;
    for (const NoteEvent& note : notes) {
        if (note.velocity != 0) {
            all.push_back(note.pitch);
        }
    }
    return all;
}

} // namespace

TEST_CASE("Chord adds its notes to each, each with its velocity", "[engine][CHD-1]")
{
    const Notes heard = made_of(device_with(EffectKind::chord, {{C::of_note(1, C::note_velocity), 50.0},
                                                                {C::of_note(2, C::note_on), 1.0},
                                                                {C::of_note(2, C::note_interval), -12.0},
                                                                {C::of_note(2, C::note_velocity), 200.0}}),
                                {{10, 60, 80}, {500, 60, 0}});
    CHECK(heard
          == Notes{{10, 60, 80}, {10, 64, 80}, {10, 67, 40}, {10, 48, 127},
                   {500, 60, 0}, {500, 64, 0}, {500, 67, 0}, {500, 48, 0}});
}

TEST_CASE("In a scale Chord counts its steps", "[engine][CHD-1]")
{
    const EffectDevice device = device_with(
        EffectKind::chord, {{C::in_scale, 1.0},
                            {C::of_note(0, C::note_interval), 2.0},
                            {C::of_note(1, C::note_interval), 4.0},
                            {C::scale + EffectScaleSetting::root, 2.0},
                            {C::scale + EffectScaleSetting::name, named("Dorian")}});
    // D minor and E minor
    CHECK(pitches_of(made_of(device, run_of({62, 64})))
          == std::vector{62, 65, 69, 64, 67, 71});
}

TEST_CASE("A pitch that is there twice sounds once and ends once", "[engine][CHD-1][MFX-2]")
{
    // 60 and 64 have 64 and 67 in common, and that with the third key too.
    const EffectDevice device = device_with(EffectKind::chord, {{C::of_note(1, C::note_interval), 4.0}});
    const Notes heard = made_of(device, {{0, 60, 100}, {0, 64, 100}, {300, 60, 0}, {600, 64, 0}});
    CHECK(heard
          == Notes{{0, 60, 100}, {0, 64, 100}, {0, 68, 100}, {300, 60, 0}, {600, 64, 0}, {600, 68, 0}});
}

TEST_CASE("Chord leaves out what is no pitch", "[engine][CHD-1]")
{
    CHECK(pitches_of(made_of(device_with(EffectKind::chord, {}), run_of({122})))
          == std::vector{122, 126});
}

TEST_CASE("Strum lets the notes come one after the other, upward or downward", "[engine][CHD-1]")
{
    const Notes key{{100, 60, 100}, {9000, 60, 0}};
    const auto up = made_of(device_with(EffectKind::chord, {{C::strum, 20.0}}), key);
    CHECK(up
          == Notes{{100, 60, 100}, {580, 64, 100}, {1060, 67, 100}, {9000, 60, 0}, {9000, 64, 0},
                   {9000, 67, 0}});
    const auto down = made_of(device_with(EffectKind::chord, {{C::strum, 20.0}, {C::direction, 1.0}}), key);
    CHECK(down
          == Notes{{100, 67, 100}, {580, 64, 100}, {1060, 60, 100}, {9000, 67, 0}, {9000, 64, 0},
                   {9000, 60, 0}});
    // Those that have not come when the key is let go do not.
    CHECK(pitches_of(made_of(device_with(EffectKind::chord, {{C::strum, 400.0}}),
                             {{0, 60, 100}, {9700, 60, 0}}))
          == std::vector{60, 64});
}

TEST_CASE("Scale moves notes to the nearest pitch, or leaves out those beside it",
          "[engine][SCA-1]")
{
    const double major = named("Major");
    const std::vector<int> played{60, 61, 62, 63, 66, 70};
    const auto with = [&](Values more) {
        more.emplace_back(S::scale + EffectScaleSetting::name, major);
        return pitches_of(made_of(device_with(EffectKind::scale, more), run_of(played)));
    };
    CHECK(with({}) == std::vector{60, 60, 62, 62, 65, 69});
    CHECK(with({{S::others, 1.0}}) == std::vector{60, 62});
    CHECK(with({{S::transpose, 12.0}}) == std::vector{72, 72, 74, 74, 77, 81});
    CHECK(with({{S::transpose, 1.0}}) == std::vector{61, 61, 63, 63, 66, 70});
    CHECK(with({{S::transpose, 1.0}, {S::transpose_first, 1.0}})
          == std::vector{60, 62, 62, 64, 67, 71});
    CHECK(with({{S::transpose, 36.0}}).size() == 6);

    // The user's own choice of pitches: C and G over the root D are D and A.
    Values own{{S::scale + EffectScaleSetting::name, static_cast<double>(named_scales().size())},
               {S::scale + EffectScaleSetting::root, 2.0}};
    for (std::size_t n = 0; n < 12; ++n) {
        own.emplace_back(S::scale + EffectScaleSetting::own + n, n == 0 || n == 7 ? 1.0 : 0.0);
    }
    CHECK(pitches_of(made_of(device_with(EffectKind::scale, own), run_of({60, 64, 67, 71})))
          == std::vector{62, 62, 69, 69});
}

TEST_CASE("Two keys that Scale moves to one pitch sound once until the last is let go",
          "[engine][SCA-1][MFX-2]")
{
    CHECK(made_of(device_with(EffectKind::scale, {}),
                  {{0, 60, 100}, {0, 61, 100}, {300, 60, 0}, {600, 61, 0}})
          == Notes{{0, 60, 100}, {600, 60, 0}});
}

TEST_CASE("Random changes pitches with a chance, by no more than it may", "[engine][NRN-1][MFX-5]")
{
    const std::vector<int> played(2000, 60);
    const auto with = [&](const Values& settings) {
        return pitches_of(made_of(device_with(EffectKind::random, settings), run_of(played), 410000));
    };
    CHECK(with({}) == played); // as it is at first
    const auto half = with({{R::pitch, 5.0}, {R::pitch_chance, 50.0}});
    CHECK(half == with({{R::pitch, 5.0}, {R::pitch_chance, 50.0}})); // the same each time
    const auto same = std::ranges::count(half, 60);
    CHECK(same > 900);
    CHECK(same < 1100);
    CHECK(std::set<int>(half.begin(), half.end())
          == std::set{55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65});
    const auto up = with({{R::pitch, 2.0}, {R::pitch_chance, 100.0}, {R::pitch_direction, static_cast<double>(R::upward)},
                          {R::in_scale, 1.0}});
    CHECK(std::set<int>(up.begin(), up.end()) == std::set{62, 64});
    const auto down = with({{R::pitch, 1.0}, {R::pitch_chance, 100.0}, {R::pitch_direction, static_cast<double>(R::downward)}});
    CHECK(std::set<int>(down.begin(), down.end()) == std::set{59});
}

TEST_CASE("Random spreads velocities and drops notes", "[engine][NRN-1]")
{
    const std::vector<int> played(1000, 60);
    const auto velocities = [&](double direction) {
        std::set<int> all;
        for (const NoteEvent& note :
             made_of(device_with(EffectKind::random, {{R::velocity, 5.0}, {R::velocity_direction, direction}}),
                     run_of(played), 210000)) {
            if (note.velocity != 0) {
                all.insert(note.velocity);
            }
        }
        return all;
    };
    CHECK(velocities(R::upward) == std::set{100, 101, 102, 103, 104, 105});
    CHECK(velocities(R::downward) == std::set{95, 96, 97, 98, 99, 100});
    CHECK(velocities(R::both) == std::set{95, 96, 97, 98, 99, 100, 101, 102, 103, 104, 105});

    const Notes left = made_of(device_with(EffectKind::random, {{R::drop, 30.0}}), run_of(played), 210000);
    const auto count = pitches_of(left).size();
    CHECK(left.size() == 2 * count);
    CHECK(count > 640);
    CHECK(count < 760);
    CHECK(made_of(device_with(EffectKind::random, {{R::drop, 100.0}}), run_of(played), 210000).empty());
}

TEST_CASE("Velocity maps all velocities by a curve, or gives every note one", "[engine][NRN-2]")
{
    const auto of = [](const Values& settings, std::uint8_t velocity) {
        const Notes made = made_of(device_with(EffectKind::velocity, settings), {{0, 60, velocity}, {9, 60, 0}});
        REQUIRE(made.size() == 2);
        return int{made[0].velocity};
    };
    for (int velocity = 1; velocity <= 127; ++velocity) {
        CHECK(of({}, static_cast<std::uint8_t>(velocity)) == velocity);
    }
    const Values narrow{{V::low, 40.0}, {V::high, 100.0}};
    CHECK(of(narrow, 1) == 40);
    CHECK(of(narrow, 64) == 70);
    CHECK(of(narrow, 127) == 100);
    CHECK(of({{V::low, 127.0}, {V::high, 1.0}}, 27) == 101); // turned round
    CHECK(of({{V::curve, 50.0}}, 64) == 100);
    CHECK(of({{V::curve, -50.0}}, 64) < 30);
    CHECK(of({{V::curve, 100.0}}, 127) == 127);
    CHECK(of({{V::mode, 1.0}, {V::value, 77.0}}, 3) == 77);
}

TEST_CASE("Whatever goes through all MIDI effects one after the other, no note hangs",
          "[engine][MFX-1][MFX-2]")
{
    const auto seed = GENERATE(Catch::Generators::range(1U, 7U));
    CAPTURE(seed);
    std::mt19937 random(seed);
    const auto below = [&random](std::uint32_t most) {
        return std::uniform_int_distribution<std::uint32_t>(0, most - 1)(random);
    };
    std::vector<EffectKind> kinds{EffectKind::chord,  EffectKind::scale,       EffectKind::random,
                                  EffectKind::velocity, EffectKind::arpeggiator, EffectKind::note_length};
    std::ranges::shuffle(kinds, random);
    Player player;
    std::vector<EffectDevice> devices;
    for (const EffectKind kind : kinds) {
        devices.push_back(device_of(kind, devices.size() + 1));
        player.add(devices.back());
    }
    std::array<bool, 128> held{};
    for (int n = 0; n < 2000; ++n) {
        Notes in;
        for (std::uint32_t k = below(3); k > 0; --k) {
            const auto pitch = static_cast<std::uint8_t>(below(128));
            held[pitch] = !held[pitch];
            in.push_back({player.at + in.size() * 50, pitch, held[pitch] ? std::uint8_t{100} : std::uint8_t{0}});
        }
        if (below(10) == 0) {
            EffectDevice& device = devices[below(static_cast<std::uint32_t>(devices.size()))];
            const auto settings = effect_type(device.effect).settings;
            for (std::size_t s = 0; s < settings.size(); ++s) {
                device.values[s] = std::floor(settings[s].min + below(1000) / 999.0 * (settings[s].max - settings[s].min));
            }
            player.effects.set(device);
            player.effects.set_bases(player.values);
            player.effects.read_settings(player.values);
        }
        if (below(40) == 0) {
            player.time.playing = !player.time.playing;
            player.time.halts = true;
        }
        player.play(in, player.at + 1);
        player.time.tick += block * player.time.ticks_per_frame;
    }
    player.time.playing = false;
    player.time.halts = true;
    Notes ends;
    for (std::uint8_t pitch = 0; pitch < 128; ++pitch) {
        if (held[pitch]) {
            ends.push_back({player.at, pitch, 0});
        }
    }
    // The longest note is of 4 bars, or 10 s.
    player.play(ends, player.at + 900000);
    player.play({}, player.at + 1);
    CHECK(player.heard.size() > 100);
    CHECK(std::ranges::none_of(player.sounds, [](bool on) { return on; }));
}
