// SPDX-License-Identifier: AGPL-3.0-or-later

// The voices of a MIDI Track: which one each note gets, which one is followed, and when each
// ends (VOX-4, VOX-7, VOX-8, VOX-10).

#include <evenflow/engine/note_voices.hpp>

#include <catch2/catch_test_macros.hpp>

#include <bitset>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <type_traits>

using evenflow::engine::NoteVoices;

namespace {

constexpr NoteVoices::Player clips = 0;
constexpr NoteVoices::Player keys = 1;

using Sounding = std::bitset<NoteVoices::count>;

std::size_t in_use(const NoteVoices& voices)
{
    std::size_t used = 0;
    for (std::size_t n = 0; n < NoteVoices::count; ++n) {
        used += voices.voice(n).in_use ? 1U : 0U;
    }
    return used;
}
// Ends the block and starts the next, and says which voice is followed.
std::optional<std::size_t> next(NoteVoices& voices, const Sounding& sounding = {},
                                double seconds = 0.01)
{
    voices.end_block(seconds, sounding);
    voices.begin_block();
    return voices.followed_before();
}

} // namespace

TEST_CASE("Notes at one pitch from two players are a voice each", "[engine][VOX-10]")
{
    STATIC_REQUIRE(std::is_trivially_copyable_v<NoteVoices>);
    NoteVoices voices;
    voices.begin_block();
    voices.note_on(clips, 60, 100, 3);
    voices.note_on(keys, 60, 50, 5);
    REQUIRE(in_use(voices) == 2);
    voices.note_off(clips, 60, 9);
    CHECK_FALSE(voices.voice(0).held);
    CHECK(voices.voice(1).held);
    REQUIRE(voices.events().size() == 3);
    CHECK(voices.events()[1].frame == 5);
    CHECK(voices.events()[1].voice == 1);
    CHECK(voices.events()[1].starts);
    CHECK_FALSE(voices.events()[2].starts);

    // The same player starts it again: its first note ends, in a voice of its own.
    voices.note_on(keys, 60, 70, 12);
    CHECK_FALSE(voices.voice(1).held);
    CHECK(voices.voice(2).velocity == 70);
    voices.note_off(keys, 61, 13); // not held
    CHECK(voices.events().size() == 5);
}

TEST_CASE("The most recent note is followed through its release, then the one held",
          "[engine][VOX-4][VOX-7]")
{
    NoteVoices voices;
    voices.begin_block();
    CHECK_FALSE(voices.followed_before());
    voices.note_on(clips, 60, 100, 0);
    voices.note_on(clips, 64, 100, 0);
    voices.note_on(clips, 67, 100, 0);
    CHECK(next(voices) == 2U);
    voices.note_off(clips, 64, 0); // not the one followed
    CHECK(next(voices) == 2U);
    voices.note_off(clips, 67, 0);
    CHECK(next(voices, Sounding{}.set(2)) == 2U); // in its release
    CHECK(next(voices, Sounding{}.set(2)) == 2U);
    CHECK(next(voices) == 0U);
    voices.note_off(clips, 60, 0);
    CHECK_FALSE(next(voices));
    CHECK(in_use(voices) == 0);

    // At the latest after 30 s, whatever still sounds.
    voices.note_on(clips, 60, 100, 0);
    voices.note_off(clips, 60, 0);
    CHECK(next(voices, Sounding{}.set(), 29.0));
    CHECK_FALSE(next(voices, Sounding{}.set(), 1.0));
}

TEST_CASE("A 65th note takes the voice that ended longest ago, or else was held longest",
          "[engine][VOX-8]")
{
    NoteVoices voices;
    voices.begin_block();
    for (std::uint8_t pitch = 0; pitch < NoteVoices::count; ++pitch) {
        voices.note_on(clips, pitch, 100, 0);
    }
    CHECK(in_use(voices) == 64);
    voices.note_on(clips, 100, 100, 1);
    CHECK(voices.voice(0).pitch == 100);
    voices.note_off(clips, 0, 2); // that note has lost its voice
    CHECK(voices.voice(0).held);

    voices.note_off(clips, 9, 3);
    voices.note_off(clips, 5, 4);
    voices.note_on(clips, 101, 100, 5);
    CHECK(voices.voice(9).pitch == 101);
    voices.note_on(clips, 102, 100, 5);
    CHECK(voices.voice(5).pitch == 102);
    voices.note_on(clips, 103, 100, 5);
    CHECK(voices.voice(1).pitch == 103);

    // Ends always have room, however many notes a block has.
    for (int again = 0; again < 100; ++again) {
        for (std::uint8_t pitch = 0; pitch < 128; ++pitch) {
            voices.note_on(clips, pitch, 100, 6);
        }
    }
    voices.end_all(7);
    CHECK(next(voices) == std::nullopt);
    CHECK(in_use(voices) == 0);
}

TEST_CASE("Each note draws a value of its own, and the same ones each time", "[engine][VOX-2]")
{
    NoteVoices one(7);
    NoteVoices same(7);
    std::set<double> drawn;
    double sum = 0.0;
    for (int n = 0; n < 1000; ++n) {
        for (NoteVoices* const voices : {&one, &same}) {
            voices->begin_block();
            voices->note_on(clips, 60, 100, 0);
        }
        const double value = one.voice(0).random;
        CHECK(value == same.voice(0).random);
        REQUIRE(std::abs(value) <= 1.0);
        drawn.insert(value);
        sum += value;
        for (NoteVoices* const voices : {&one, &same}) {
            voices->note_off(clips, 60, 0);
            voices->end_block(0.01, {});
        }
    }
    CHECK(drawn.size() == 1000);
    CHECK(std::abs(sum / 1000.0) < 0.06);
}
