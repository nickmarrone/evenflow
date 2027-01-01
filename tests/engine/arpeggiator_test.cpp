// SPDX-License-Identifier: AGPL-3.0-or-later

// The Arpeggiator on lists of notes (ARP-1 to ARP-4).

#include "note_effect_player.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <set>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

using A = ArpeggiatorSetting;

constexpr std::uint32_t sixteenth = quarter / 4;
constexpr std::uint32_t bar = 4 * quarter;

EffectDevice arpeggiator(const std::vector<std::pair<std::size_t, double>>& settings = {})
{
    EffectDevice device = device_of(EffectKind::arpeggiator);
    for (const auto& [setting, value] : settings) {
        device.values[setting] = value;
    }
    return device;
}

// Plays with the transport on the ticks that the frames are at, as a track does.
struct Rig {
    explicit Rig(const EffectDevice& device) { player.add(device); }
    void play(const Notes& notes, std::uint64_t until)
    {
        std::size_t next = 0;
        while (player.at < until) {
            Notes in;
            for (; next < notes.size() && notes[next].frame < player.at + block; ++next) {
                in.push_back(notes[next]);
            }
            player.time.tick = tick;
            player.play(in, player.at + 1);
            tick += block * player.time.ticks_per_frame;
        }
    }
    [[nodiscard]] Notes starts() const
    {
        Notes all = player.heard;
        std::erase_if(all, [](const NoteEvent& each) { return each.velocity == 0; });
        return all;
    }
    [[nodiscard]] std::vector<int> pitches() const
    {
        std::vector<int> all;
        for (const NoteEvent& each : starts()) {
            all.push_back(each.pitch);
        }
        return all;
    }
    Player player;
    double tick = 0.0;
};

// 64, 60 and 67, pressed in that order.
const Notes chord{{0, 64, 90}, {0, 60, 100}, {0, 67, 80}};

} // namespace

TEST_CASE("The Arpeggiator plays the held notes in each order", "[engine][ARP-1]")
{
    struct Case {
        std::size_t order;
        double octaves;
        std::vector<int> pitches;
    };
    const Case each = GENERATE(
        Case{A::up, 1.0, {60, 64, 67, 60, 64, 67, 60, 64}},
        Case{A::up, 2.0, {60, 64, 67, 72, 76, 79, 60, 64}},
        Case{A::down, 1.0, {67, 64, 60, 67, 64, 60, 67, 64}},
        Case{A::down, 2.0, {79, 76, 72, 67, 64, 60, 79, 76}},
        Case{A::up_and_down, 1.0, {60, 64, 67, 64, 60, 64, 67, 64}},
        Case{A::down_and_up, 1.0, {67, 64, 60, 64, 67, 64, 60, 64}},
        Case{A::as_played, 1.0, {64, 60, 67, 64, 60, 67, 64, 60}},
        Case{A::together, 2.0, {64, 60, 67, 76, 72, 79, 64, 60, 67, 76, 72, 79, 64, 60, 67, 76,
                                72, 79, 64, 60, 67, 76, 72, 79}});
    CAPTURE(each.order, each.octaves);
    Rig rig(arpeggiator({{A::order, static_cast<double>(each.order)}, {A::octaves, each.octaves}}));
    rig.play(chord, 8 * sixteenth - block);
    CHECK(rig.pitches() == each.pitches);
    for (const NoteEvent& note : rig.starts()) {
        CHECK(note.frame % sixteenth == 0);
    }
}

TEST_CASE("One held note is played on every step, whatever the order", "[engine][ARP-1]")
{
    for (std::size_t order = 0; order <= A::walk; ++order) {
        CAPTURE(order);
        Rig rig(arpeggiator({{A::order, static_cast<double>(order)}}));
        rig.play({{0, 60, 100}}, 4 * sixteenth - block);
        CHECK(rig.pitches() == std::vector{60, 60, 60, 60});
        CHECK(rig.player.heard[1].frame == 4800); // 80 % of a step
    }
}

TEST_CASE("Random never plays a note twice in a row, and Walk goes to one beside it",
          "[engine][ARP-1][MFX-5]")
{
    const Notes five{{0, 60, 100}, {0, 62, 100}, {0, 64, 100}, {0, 65, 100}, {0, 67, 100}};
    const std::vector<int> all{60, 62, 64, 65, 67};
    const auto played = [&](std::size_t order) {
        Rig rig(arpeggiator({{A::order, static_cast<double>(order)},
                             {A::start_again, static_cast<double>(A::with_first_key)}}));
        rig.play(five, 400 * sixteenth - block);
        return rig.pitches();
    };
    const std::vector<int> random = played(A::random);
    REQUIRE(random.size() == 400);
    CHECK(std::set<int>(random.begin(), random.end()).size() == 5);
    CHECK(std::ranges::adjacent_find(random) == random.end());
    CHECK(played(A::random) == random); // the same every time from the start
    const std::vector<int> walk = played(A::walk);
    CHECK(std::set<int>(walk.begin(), walk.end()).size() == 5);
    for (std::size_t n = 1; n < walk.size(); ++n) {
        const auto place = [&](int pitch) { return std::ranges::find(all, pitch) - all.begin(); };
        CHECK(std::abs(place(walk[n]) - place(walk[n - 1])) == 1);
    }
}

TEST_CASE("The Arpeggiator has every rate, in notes and in time", "[engine][ARP-2]")
{
    // From 1/64 triplet on, in 1/192 of a whole note.
    const std::vector<int> lengths{2, 3, 0, 4, 6, 9, 8, 12, 18, 16, 24, 36, 32, 48, 72, 64, 96, 144, 192};
    for (std::size_t n = 0; n < A::notes; ++n) {
        CAPTURE(n);
        Rig rig(arpeggiator({{A::note, static_cast<double>(n)}, {A::start_again, static_cast<double>(A::with_first_key)}}));
        rig.play({{0, 60, 100}}, 5 * bar);
        const Notes heard = rig.starts();
        REQUIRE(heard.size() >= 3);
        const double step = lengths[n] == 0 ? bar * 4.5 / 192.0 : bar * static_cast<double>(lengths[n]) / 192.0;
        for (std::size_t k = 0; k < heard.size(); ++k) {
            CHECK(heard[k].frame == static_cast<std::uint64_t>(std::ceil(static_cast<double>(k) * step - 1e-6)));
        }
    }
    for (const double ms : {10.0, 125.0, 1000.0}) {
        CAPTURE(ms);
        Rig rig(arpeggiator({{A::unit, static_cast<double>(A::by_time)}, {A::milliseconds, ms}, {A::start_again, static_cast<double>(A::with_first_key)}}));
        rig.play({{100, 60, 100}}, 4 * bar);
        const Notes heard = rig.starts();
        REQUIRE(heard.size() >= 4);
        for (std::size_t k = 0; k < heard.size(); ++k) {
            CHECK(heard[k].frame == 100 + k * static_cast<std::uint64_t>(ms * 48.0));
        }
    }
}

TEST_CASE("Gate, Swing and Repeats", "[engine][ARP-2]")
{
    SECTION("a gate of less than a step leaves a gap, one of more runs into the next")
    {
        for (const double gate : {1.0, 50.0, 100.0, 200.0}) {
            CAPTURE(gate);
            Rig rig(arpeggiator({{A::gate, gate}}));
            rig.play({{0, 60, 100}, {0, 64, 100}}, bar - block);
            const auto end = std::ranges::find_if(rig.player.heard, [](const NoteEvent& each) {
                return each.pitch == 60 && each.velocity == 0;
            });
            REQUIRE(end != rig.player.heard.end());
            CHECK(end->frame == static_cast<std::uint64_t>(sixteenth * gate / 100.0));
        }
    }
    SECTION("the second of two steps comes later")
    {
        Rig rig(arpeggiator({{A::swing, 75.0}}));
        rig.play({{0, 60, 100}}, 4 * sixteenth - block);
        CHECK(rig.starts()
              == Notes{{0, 60, 100}, {9000, 60, 100}, {12000, 60, 100}, {21000, 60, 100}});
    }
    SECTION("each note is repeated")
    {
        Rig rig(arpeggiator({{A::repeats, 3.0}}));
        rig.play(chord, 7 * sixteenth - block);
        CHECK(rig.pitches() == std::vector{60, 60, 60, 64, 64, 64, 67});
    }
}

TEST_CASE("The pattern has steps with a velocity, an octave, rests and ties", "[engine][ARP-3]")
{
    using S = A;
    const std::vector<std::pair<std::size_t, double>> pattern{
        {S::steps, 5.0},
        {S::gate, 50.0},
        {S::of_step(1, S::step_on), 0.0},
        {S::of_step(2, S::step_velocity), 50.0},
        {S::of_step(2, S::step_octave), -1.0},
        {S::of_step(3, S::step_tie), 1.0},
        {S::of_step(4, S::step_velocity), 200.0}};
    SECTION("while it is on")
    {
        auto on = pattern;
        on.emplace_back(S::pattern, 1.0);
        Rig rig(arpeggiator(on));
        rig.play(chord, 6 * sixteenth - block);
        CHECK(rig.player.heard
              == Notes{{0, 60, 100},
                       {3000, 60, 0},
                       {12000, 52, 45},
                       {21000, 52, 0}, // through the tie
                       {24000, 67, 127},
                       {27000, 67, 0},
                       {30000, 60, 100},
                       {33000, 60, 0}});
    }
    SECTION("and off by default")
    {
        Rig rig(arpeggiator(pattern));
        rig.play(chord, 3 * sixteenth - block);
        CHECK(rig.starts() == Notes{{0, 60, 100}, {6000, 64, 90}, {12000, 67, 80}});
    }
}

TEST_CASE("Hold goes on without the keys until others are pressed", "[engine][ARP-4]")
{
    Rig rig(arpeggiator({{A::hold, 1.0}}));
    rig.play({{0, 60, 100},
              {0, 64, 100},
              {100, 60, 0},
              {200, 64, 0},
              {4 * sixteenth - 10, 72, 100},
              {4 * sixteenth + 10, 72, 0}},
             6 * sixteenth - block);
    CHECK(rig.pitches() == std::vector{60, 64, 60, 64, 72, 72});

    // As the transport stops it is over (MFX-2).
    rig.player.time.playing = false;
    rig.player.time.halts = true;
    const std::size_t before = rig.starts().size();
    rig.play({}, 12 * sixteenth);
    CHECK(rig.starts().size() == before);
    CHECK(std::ranges::none_of(rig.player.sounds, [](bool on) { return on; }));
}

TEST_CASE("The Arpeggiator starts again with the first key, every key or the bar",
          "[engine][ARP-4]")
{
    // Three notes in steps that a bar has 16 of, and one more key in the middle.
    const auto played = [](std::size_t start) {
        Rig rig(arpeggiator({{A::start_again, static_cast<double>(start)}}));
        rig.play({{0, 60, 100}, {0, 64, 100}, {0, 67, 100}, {7 * sixteenth - 10, 72, 100}},
                 18 * sixteenth - block);
        return rig.pitches();
    };
    const std::vector<int> first{60, 64, 67, 60, 64, 67, 60};
    const auto then = [&](std::vector<int> more) {
        more.insert(more.begin(), first.begin(), first.end());
        return more;
    };
    CHECK(played(A::with_first_key)
          == then({72, 60, 64, 67, 72, 60, 64, 67, 72, 60, 64}));
    CHECK(played(A::with_every_key)
          == then({60, 64, 67, 72, 60, 64, 67, 72, 60, 64, 67}));
    CHECK(played(A::with_bar) == then({72, 60, 64, 67, 72, 60, 64, 67, 72, 60, 64}));

    // And where the bar is what tells: five steps in, with three notes.
    Rig rig(arpeggiator({{A::note, 6.0}})); // 1/16 triplet, 24 a bar
    rig.play({{0, 60, 100}, {0, 62, 100}, {0, 64, 100}, {0, 65, 100}, {0, 67, 100}},
             bar + quarter / 6 - block);
    const std::vector<int> pitches = rig.pitches();
    REQUIRE(pitches.size() == 25);
    CHECK(pitches[23] == 65);
    CHECK(pitches[24] == 60);
}

TEST_CASE("While the transport stands still the steps run from the first key",
          "[engine][ARP-4][MFX-3]")
{
    Rig rig(arpeggiator());
    rig.player.time.playing = false;
    rig.play({{1234, 60, 100}, {1234, 64, 100}, {1234 + 3 * sixteenth, 60, 0},
              {1234 + 3 * sixteenth, 64, 0}},
             bar);
    CHECK(rig.starts()
          == Notes{{1234, 60, 100}, {1234 + sixteenth, 64, 100}, {1234 + 2 * sixteenth, 60, 100}});
}

TEST_CASE("A key between two steps waits for the next one, on the bars of the transport",
          "[engine][ARP-2][MFX-3]")
{
    Rig rig(arpeggiator());
    rig.play({{1000, 60, 100}}, 3 * sixteenth - block);
    CHECK(rig.starts() == Notes{{6000, 60, 100}, {12000, 60, 100}});
}

TEST_CASE("The steps stay on their ticks through a tempo ramp", "[engine][ARP-2][MFX-3]")
{
    Rig rig(arpeggiator({{A::start_again, static_cast<double>(A::with_first_key)}, {A::swing, 60.0}}));
    std::vector<double> ticks; // where each block begins
    const Notes key{{0, 60, 100}};
    while (rig.tick < 8.0 * 4.0 * ticks_per_quarter_note) {
        ticks.push_back(rig.tick);
        rig.player.time.ticks_per_frame = 3.36 * (0.5 + 0.0005 * static_cast<double>(ticks.size()));
        rig.play(rig.player.at == 0 ? key : Notes{}, rig.player.at + 1);
    }
    ticks.push_back(rig.tick);
    const Notes heard = rig.starts();
    REQUIRE(heard.size() >= 127);
    const double step = ticks_per_quarter_note / 4.0;
    for (std::size_t n = 0; n < heard.size(); ++n) {
        CAPTURE(n);
        const double should = static_cast<double>(n / 2) * 2.0 * step + (n % 2 != 0 ? 1.2 * step : 0.0);
        const std::size_t in = heard[n].frame / block;
        const double per_frame = (ticks[in + 1] - ticks[in]) / block;
        const double is = ticks[in] + static_cast<double>(heard[n].frame % block) * per_frame;
        CHECK(is >= should - 0.01);
        CHECK(is < should + per_frame);
    }
}

TEST_CASE("Whatever is played into the Arpeggiator, no note hangs", "[engine][ARP-4][MFX-2]")
{
    const auto seed = GENERATE(Catch::Generators::range(1U, 9U));
    CAPTURE(seed);
    std::mt19937 random(seed);
    const auto below = [&random](std::uint32_t most) {
        return std::uniform_int_distribution<std::uint32_t>(0, most - 1)(random);
    };
    EffectDevice device = arpeggiator();
    for (std::size_t step = 0; step < A::most_steps; ++step) {
        device.values[A::of_step(step, A::step_on)] = below(4) != 0 ? 1.0 : 0.0;
        device.values[A::of_step(step, A::step_octave)] = static_cast<double>(below(7)) - 3.0;
        device.values[A::of_step(step, A::step_tie)] = below(3) == 0 ? 1.0 : 0.0;
    }
    Rig rig(device);
    std::array<bool, 128> held{};
    for (int n = 0; n < 3000; ++n) {
        Notes in;
        for (std::uint32_t k = below(4); k > 0; --k) {
            const auto pitch = static_cast<std::uint8_t>(below(128));
            held[pitch] = !held[pitch];
            in.push_back({rig.player.at + (in.empty() ? 0 : in.back().frame - rig.player.at),
                          pitch, held[pitch] ? std::uint8_t{100} : std::uint8_t{0}});
        }
        if (below(8) == 0) {
            for (std::size_t s = 0; s < A::first_step; ++s) {
                const EffectSetting& setting = effect_type(EffectKind::arpeggiator).settings[s];
                device.values[s] = std::floor(setting.min + below(1000) / 999.0 * (setting.max - setting.min));
            }
            rig.player.effects.set(device);
            rig.player.effects.set_bases(rig.player.values);
            rig.player.effects.read_settings(rig.player.values);
        }
        if (below(30) == 0) {
            rig.player.time.playing = !rig.player.time.playing;
            rig.player.time.halts = true;
        }
        if (below(20) == 0) {
            rig.tick = below(100000);
        }
        rig.play(in, rig.player.at + 1);
    }
    device.values[A::hold] = 0.0;
    rig.player.effects.set(device);
    rig.player.effects.set_bases(rig.player.values);
    rig.player.effects.read_settings(rig.player.values);
    Notes ends;
    for (std::uint8_t pitch = 0; pitch < 128; ++pitch) {
        if (held[pitch]) {
            ends.push_back({rig.player.at, pitch, 0});
        }
    }
    rig.play(ends, rig.player.at + 20 * bar);
    CHECK(rig.starts().size() > 500);
    CHECK(std::ranges::none_of(rig.player.sounds, [](bool on) { return on; }));
}
