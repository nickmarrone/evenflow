// SPDX-License-Identifier: AGPL-3.0-or-later

// The memory for what comes in on an armed track (REC-38), and the file that is made of it.

#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/sound_memory.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

float sound_at(std::uint64_t frame)
{
    return static_cast<float>(frame % 8'191) / 8'192.0F;
}

// Up to that many frames in all, as the app does it.
void fill(SoundMemory& memory, std::uint64_t until, bool looked_after = true)
{
    std::vector<float> left(250);
    std::vector<float> right(250);
    while (memory.frames() < until) {
        for (std::size_t n = 0; n < left.size(); ++n) {
            left[n] = sound_at(memory.frames() + n);
            right[n] = -left[n];
        }
        memory.write(left.data(), right.data(), left.size(), 7'000 + memory.frames());
        if (looked_after) {
            memory.make_room();
        }
    }
}

} // namespace

TEST_CASE("The memory has the last seconds of what came in, as it came in", "[engine][REC-38]")
{
    SoundMemory memory(2, 1'000, 25.0);
    CHECK_FALSE(memory.from_frame());
    CHECK(memory.oldest() == 0);
    fill(memory, 20'000);
    CHECK(memory.from_frame() == 7'000);
    CHECK(memory.oldest() == 0);

    fill(memory, 123'000);
    CHECK(memory.from_frame() == 7'000);
    CHECK(memory.frames() == 123'000);
    CHECK(memory.oldest() == 98'000);
    const auto all = memory.read(98'000, 25'000);
    REQUIRE(all);
    REQUIRE(all->size() == 2);
    bool same = true;
    for (std::size_t n = 0; n < 25'000; ++n) {
        same = same && (*all)[0][n] == sound_at(98'000 + n) && (*all)[1][n] == -(*all)[0][n];
    }
    CHECK(same);
    CHECK_FALSE(memory.read(122'000, 1'001)); // not there yet
    CHECK_FALSE(memory.read(70'000, 100));    // written over
}

TEST_CASE("Where there was no room yet the memory is silent, and goes on after it",
          "[engine][REC-38]")
{
    SoundMemory memory(1, 1'000, 60.0);
    fill(memory, 45'000, false); // nobody looked after it for that long
    const auto there = memory.read(29'999, 2);
    REQUIRE(there);
    CHECK((*there)[0][0] == sound_at(29'999));
    CHECK((*there)[0][1] == 0.0F);
    memory.make_room();
    fill(memory, 52'000);
    CHECK(memory.read(51'000, 1)->front()[0] == sound_at(51'000));
}

TEST_CASE("The memory takes four bytes a sample", "[engine][REC-39]")
{
    // About 23 MB a minute in stereo at 48 kHz.
    CHECK(SoundMemory::bytes(2, 48'000, 60.0) == 23'040'000);
}

TEST_CASE("A sound that is written to a file is read as it was", "[engine][REC-38]")
{
    const TempFolder folder;
    std::vector<float> left(100'000);
    for (std::size_t n = 0; n < left.size(); ++n) {
        left[n] = sound_at(n) * 3.0F; // above full scale too
    }
    std::vector<float> right(left.rbegin(), left.rend());
    write_audio_file(folder.path() / "kept.wav", AudioData(48'000, {left, right}));
    const AudioData read = read_audio_file(folder.path() / "kept.wav");
    CHECK(read.sample_rate() == 48'000);
    REQUIRE(read.channel_count() == 2);
    REQUIRE(read.frames() == left.size());
    CHECK(std::ranges::equal(read.channel(0), left));
    CHECK(std::ranges::equal(read.channel(1), right));
    CHECK_THROWS(write_audio_file(folder.path() / "nowhere" / "kept.wav", read));
}
