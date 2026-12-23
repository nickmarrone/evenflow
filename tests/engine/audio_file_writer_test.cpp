// SPDX-License-Identifier: AGPL-3.0-or-later

// Writing audio files (EXP-6 to EXP-8, EXP-11), read back with our own readers and, where it is
// installed, with libsndfile (TEST-15).

#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/audio_file_writer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numbers>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef __linux__
#include <dlfcn.h>
#endif

using namespace evenflow::engine;
using evenflow::test::TempFolder;

namespace {

using Sides = std::array<std::vector<float>, 2>;

// What is hard for a format that packs: silence, a held value, a tone alike on both sides,
// noise at full scale, a square of the highest and lowest values, and an odd number of samples.
Sides hard_to_pack(double step)
{
    Sides sides;
    std::minstd_rand random(3);
    const auto add = [&](double left, double right) {
        const auto whole = [step](double value) {
            return static_cast<float>(
                std::clamp(std::round(value / step) * step, -1.0, 1.0 - step));
        };
        sides[0].push_back(whole(left));
        sides[1].push_back(whole(right));
    };
    const auto noise = [&] { return static_cast<double>(random() % 2'000'001) / 1e6 - 1.0; };
    for (int n = 0; n < 5000; ++n) {
        add(0.0, 0.0);
    }
    for (int n = 0; n < 5000; ++n) {
        add(0.25, -1.0);
    }
    for (int n = 0; n < 20'000; ++n) {
        const double tone = 0.7 * std::sin(2.0 * std::numbers::pi * 440.0 * n / 48'000.0);
        add(tone, 0.9 * tone + 0.001 * noise());
    }
    for (int n = 0; n < 9000; ++n) {
        add(noise(), noise());
    }
    for (int n = 0; n < 5003; ++n) {
        const bool up = n / 3 % 2 == 0;
        add(up ? 1.0 : -1.0, up ? -1.0 : 1.0);
    }
    return sides;
}

std::filesystem::path written(const TempFolder& folder, const Sides& sides, std::uint32_t rate,
                              const AudioFileFormat& format,
                              std::uint64_t limit = AudioFileWriter::most_bytes)
{
    const auto file = folder.path() / "written";
    AudioFileWriter writer(file, rate, format, 0, limit);
    // In pieces that match nothing of the format.
    for (std::size_t at = 0; at < sides[0].size(); at += 777) {
        const std::size_t count = std::min<std::size_t>(777, sides[0].size() - at);
        writer.write(std::span(sides[0]).subspan(at, count),
                     std::span(sides[1]).subspan(at, count));
    }
    writer.finish();
    return file;
}

void check_equal(const AudioData& read, const Sides& sides, std::uint32_t rate)
{
    CHECK(read.sample_rate() == rate);
    REQUIRE(read.channel_count() == 2);
    REQUIRE(read.frames() == sides[0].size());
    CHECK(std::ranges::equal(read.channel(0), sides[0]));
    CHECK(std::ranges::equal(read.channel(1), sides[1]));
}

double step_of(int bits) { return bits == 16 ? 0x1p-15 : 0x1p-23; }

const std::vector<AudioFileFormat> formats{
    {AudioFileKind::wav, 16},  {AudioFileKind::wav, 24},  {AudioFileKind::wav, 32},
    {AudioFileKind::aiff, 16}, {AudioFileKind::aiff, 24}, {AudioFileKind::aiff, 32},
    {AudioFileKind::flac, 16}, {AudioFileKind::flac, 24}};

} // namespace

TEST_CASE("Every format is read back equal, at every rate", "[engine][EXP-6][TEST-15][acceptance]")
{
    const TempFolder folder;
    for (const AudioFileFormat& format : formats) {
        const Sides sides = hard_to_pack(step_of(format.bits));
        for (const std::uint32_t rate : {44'100U, 48'000U, 88'200U, 96'000U, 176'400U, 192'000U}) {
            CAPTURE(static_cast<int>(format.kind), format.bits, rate);
            check_equal(read_audio_file(written(folder, sides, rate, format)), sides, rate);
        }
    }
    CHECK_FALSE(AudioFileFormat{AudioFileKind::flac, 32}.valid());
    CHECK_FALSE(AudioFileFormat{AudioFileKind::mp3, 16}.valid());
    CHECK_THROWS_AS(AudioFileWriter(folder.path() / "none", 48'000, {AudioFileKind::wav, 20}),
                    std::invalid_argument);
}

TEST_CASE("FLAC files are smaller, and may be of any length", "[engine][EXP-6]")
{
    const TempFolder folder;
    const Sides whole = hard_to_pack(step_of(24));
    const auto size = [&](AudioFileKind kind) {
        return std::filesystem::file_size(written(folder, whole, 48'000, {kind, 24}));
    };
    CHECK(size(AudioFileKind::flac) < size(AudioFileKind::wav) * 3 / 4);
    for (const std::size_t frames : {std::size_t{1}, std::size_t{2}, std::size_t{5},
                                     std::size_t{4096}, std::size_t{4097}}) {
        Sides part;
        for (std::size_t side = 0; side < 2; ++side) {
            part[side].assign(whole[side].begin() + 20'000,
                              whole[side].begin() + 20'000 + static_cast<std::ptrdiff_t>(frames));
        }
        check_equal(read_audio_file(written(folder, part, 48'000, {AudioFileKind::flac, 24})),
                    part, 48'000);
    }
}

TEST_CASE("A WAV file over the limit of its sizes is an RF64 file, and an AIFF file is refused",
          "[engine][EXP-6]")
{
    const TempFolder folder;
    const Sides sides = hard_to_pack(step_of(24));
    const auto file = written(folder, sides, 48'000, {AudioFileKind::wav, 24}, 100'000);
    std::array<char, 4> tag{};
    std::ifstream(file, std::ios::binary).read(tag.data(), tag.size());
    CHECK(std::string(tag.data(), tag.size()) == "RF64");
    check_equal(read_audio_file(file), sides, 48'000);
    std::filesystem::remove(file);
    CHECK_THROWS_AS(written(folder, sides, 48'000, {AudioFileKind::aiff, 24}, 100'000),
                    std::runtime_error);
    CHECK(std::filesystem::is_empty(folder.path()));
}

TEST_CASE("Levels above 0 dBFS are kept with floats, and else cut off and counted",
          "[engine][EXP-8][TEST-15]")
{
    const TempFolder folder;
    const std::vector<float> left{0.5F, 1.0F, 1.25F, -1.0F};
    const std::vector<float> right{-1.5F, 0.0F, 2.0F, -0.25F};
    for (const AudioFileFormat& format : formats) {
        CAPTURE(static_cast<int>(format.kind), format.bits);
        const auto file = folder.path() / "loud";
        AudioFileWriter writer(file, 48'000, format);
        writer.write(left, right);
        writer.finish();
        CHECK(writer.peak() == 2.0F);
        CHECK(writer.clipped() == (format.floating() ? 0U : 3U));
        const AudioData read = read_audio_file(file);
        if (format.floating()) {
            CHECK(std::ranges::equal(read.channel(0), left));
            CHECK(std::ranges::equal(read.channel(1), right));
        } else {
            const auto top = static_cast<float>(1.0 - step_of(format.bits));
            CHECK(std::ranges::equal(read.channel(0), std::vector{0.5F, top, top, -1.0F}));
            CHECK(std::ranges::equal(read.channel(1), std::vector{-1.0F, 0.0F, top, -0.25F}));
        }
    }
}

TEST_CASE("Dither is triangular noise of one step to either side, and the same each time",
          "[engine][EXP-7][EXP-13][TEST-15]")
{
    const TempFolder folder;
    const int bits = GENERATE(16, 24);
    const double step = step_of(bits);
    const std::size_t count = 200'000;
    // Three tenths of a step, which without dither is lost.
    const Sides sides{std::vector<float>(count, static_cast<float>(0.3 * step)),
                      std::vector<float>(count, 0.0F)};
    AudioFileFormat format{AudioFileKind::wav, bits, true};
    const AudioData read = read_audio_file(written(folder, sides, 48'000, format));
    for (const std::size_t side : {std::size_t{0}, std::size_t{1}}) {
        const double level = side == 0 ? 0.3 : 0.0;
        double sum = 0.0;
        double squares = 0.0;
        std::array<double, 3> share{}; // of -1, 0 and 1
        for (const float sample : read.channel(side)) {
            const double steps = static_cast<double>(sample) / step;
            REQUIRE(std::abs(steps) <= 1.0);
            sum += steps - level;
            squares += (steps - level) * (steps - level);
            share[static_cast<std::size_t>(steps + 1.0)] += 1.0 / static_cast<double>(count);
        }
        // The level is there on average, and the noise is a quarter of a step squared at any
        // level: a sixth of the dither and a twelfth of the rounding.
        CHECK(std::abs(sum / static_cast<double>(count)) < 0.01);
        CHECK(std::abs(squares / static_cast<double>(count) - 0.25) < 0.01);
        if (side == 1) {
            // What a triangle from -1 to 1 leaves beyond half a step.
            CHECK(std::abs(share[0] - 0.125) < 0.005);
            CHECK(std::abs(share[2] - 0.125) < 0.005);
        }
    }
    const AudioData again = read_audio_file(written(folder, sides, 48'000, format));
    CHECK(std::ranges::equal(read.channel(0), again.channel(0)));
    format.dither = false;
    const AudioData plain = read_audio_file(written(folder, sides, 48'000, format));
    CHECK(std::ranges::all_of(plain.channel(0), [](float each) { return each == 0.0F; }));
}

#ifdef __linux__
TEST_CASE("Another program's reader accepts the files", "[engine][EXP-6][TEST-15]")
{
    // libsndfile, which many programs read files with, as its header has it.
    struct Info {
        std::int64_t frames;
        int rate;
        int channels;
        int format;
        int sections;
        int seekable;
    };
    void* const library = dlopen("libsndfile.so.1", RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        SKIP("libsndfile is not installed");
    }
    const auto open = reinterpret_cast<void* (*)(const char*, int, Info*)>(dlsym(library, "sf_open"));
    const auto read = reinterpret_cast<std::int64_t (*)(void*, float*, std::int64_t)>(
        dlsym(library, "sf_readf_float"));
    const auto close = reinterpret_cast<int (*)(void*)>(dlsym(library, "sf_close"));
    REQUIRE(open != nullptr);
    REQUIRE(read != nullptr);
    REQUIRE(close != nullptr);

    const TempFolder folder;
    const auto check = [&](const AudioFileFormat& format, std::uint64_t limit) {
        CAPTURE(static_cast<int>(format.kind), format.bits, limit);
        const Sides sides = hard_to_pack(step_of(format.bits));
        const auto path = written(folder, sides, 96'000, format, limit);
        Info info{};
        void* const file = open(path.c_str(), 0x10, &info);
        REQUIRE(file != nullptr);
        CHECK(info.frames == static_cast<std::int64_t>(sides[0].size()));
        CHECK(info.rate == 96'000);
        CHECK(info.channels == 2);
        std::vector<float> samples(2 * sides[0].size());
        CHECK(read(file, samples.data(), info.frames) == info.frames);
        (void)close(file);
        bool equal = true;
        for (std::size_t n = 0; n < samples.size(); ++n) {
            equal = equal && samples[n] == sides[n % 2][n / 2];
        }
        CHECK(equal);
    };
    for (const AudioFileFormat& format : formats) {
        check(format, AudioFileWriter::most_bytes);
    }
    check({AudioFileKind::wav, 24}, 100'000); // RF64
    (void)dlclose(library);
}
#endif
