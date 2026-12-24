// SPDX-License-Identifier: AGPL-3.0-or-later

// Long sounds that are played from the disk (DSK-1 to DSK-7): reading any stretch of a
// file, and the parts of one that come and go.

#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/disk_sound.hpp>
#include <evenflow/engine/resample.hpp>
#include <evenflow/engine/reverse.hpp>
#include <evenflow/engine/sound_source.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

constexpr std::size_t part = DiskSound::part_frames;

std::vector<float> noise(std::size_t frames, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> level(-1.0F, 1.0F);
    std::vector<float> samples(frames);
    std::ranges::generate(samples, [&] { return level(random); });
    return samples;
}

// Whether stretches of `source`, long and short, are those of `whole`.
bool same(const SoundSource& source, const AudioData& whole)
{
    if (source.frames() != whole.frames() || source.channel_count() != whole.channel_count()
        || source.sample_rate() != whole.sample_rate()) {
        return false;
    }
    std::mt19937 random(1);
    for (int n = 0; n < 40; ++n) {
        const std::size_t first = n == 0 ? 0 : random() % whole.frames();
        const std::size_t left = whole.frames() - first;
        const std::size_t count = n < 2 ? left : 1 + random() % std::min<std::size_t>(left, 9'000);
        std::vector<std::vector<float>> got(whole.channel_count(), std::vector<float>(count));
        std::vector<float*> into;
        for (std::vector<float>& channel : got) {
            into.push_back(channel.data());
        }
        source.read(first, count, into);
        for (std::size_t c = 0; c < got.size(); ++c) {
            if (!std::ranges::equal(got[c], whole.channel(c).subspan(first, count))) {
                return false;
            }
        }
    }
    return true;
}

// Each sample is its place, and in the right channel less than nothing.
class Counting final : public SoundSource {
public:
    explicit Counting(std::size_t frames) : frames_(frames) {}
    [[nodiscard]] std::uint32_t sample_rate() const noexcept override { return 48'000; }
    [[nodiscard]] std::size_t channel_count() const noexcept override { return 2; }
    [[nodiscard]] std::size_t frames() const noexcept override { return frames_; }
    void read(std::size_t first, std::size_t count, std::span<float* const> into) const override
    {
        ++reads;
        while (stands_still) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (gone) {
            throw AudioFileError("\"long.wav\" is gone.");
        }
        for (std::size_t n = 0; n < count; ++n) {
            into[0][n] = static_cast<float>(first + n);
            into[1][n] = -static_cast<float>(first + n);
        }
    }
    mutable std::atomic<int> reads{0};
    std::atomic<bool> stands_still{false};
    std::atomic<bool> gone{false};

private:
    std::size_t frames_;
};

bool comes(const std::function<bool()>& there)
{
    for (int n = 0; n < 5'000; ++n) {
        if (there()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

bool holds_and_lets_go(const DiskSound& sound, std::size_t first, std::size_t end)
{
    if (!sound.hold(first, end)) {
        return false;
    }
    sound.release(first, end);
    return true;
}

} // namespace

TEST_CASE("Any stretch of a WAV file is what reading all of it gives", "[engine][DSK-1][AUD-1]")
{
    TempFolder folder;
    const std::filesystem::path file = folder.path() / "sound.wav";
    const std::size_t channels = GENERATE(1U, 2U);
    std::vector<std::vector<float>> sound;
    for (unsigned c = 0; c < channels; ++c) {
        sound.push_back(noise(50'001, c));
    }
    write_file(file, float_wav_file(44'100, sound));
    const std::shared_ptr<const SoundSource> source = open_wav(file);
    const AudioData whole = read_audio_file(file);
    CHECK(same(*source, whole));
    CHECK(same(*backwards(source), reversed(whole)));
    CHECK_THROWS_AS(open_wav(folder.path() / "none.wav"), AudioFileError);
}

TEST_CASE("Any stretch at another rate is what converting all of it gives, bit for bit",
          "[engine][DSK-1][DSK-4][AUD-5]")
{
    TempFolder folder;
    const std::filesystem::path file = folder.path() / "sound.wav";
    const auto [from, to] = GENERATE(std::pair{44'100U, 48'000U}, std::pair{48'000U, 44'100U},
                                     std::pair{96'000U, 48'000U}, std::pair{22'050U, 48'000U});
    write_file(file, float_wav_file(from, {noise(30'011, 5), noise(30'011, 6)}));
    const std::shared_ptr<const SoundSource> source = at_rate(open_wav(file), to);
    REQUIRE(source != nullptr);
    const AudioData whole = resample(read_audio_file(file), to);
    CHECK(same(*source, whole));
    CHECK(same(*backwards(source), reversed(whole)));
}

TEST_CASE("Between odd rates sound is not converted in parts", "[engine][DSK-4]")
{
    const auto source = std::make_shared<const Counting>(1'000);
    CHECK(at_rate(source, 48'000) == source);
    CHECK(at_rate(source, 47'999) == nullptr);
}

TEST_CASE("The parts of a long sound come when they are asked for, and stay while they are held",
          "[engine][DSK-5]")
{
    const auto source = std::make_shared<const Counting>(5 * part + 100);
    const auto sound = std::make_shared<const DiskSound>(source);
    CHECK(sound->frames() == 5 * part + 100);
    CHECK(sound->bytes() == 0);
    CHECK_FALSE(sound->hold(0, 1));
    CHECK(sound->hold(7, 7)); // nothing at all

    DiskReader reader;
    reader.add(sound);
    sound->want(part - 1, 2 * part + 1, true);
    CHECK(comes([&] { return holds_and_lets_go(*sound, 0, 3 * part); }));
    CHECK_FALSE(sound->hold(2 * part, 3 * part + 1)); // the last of it is not there
    CHECK(source->reads == 3);
    CHECK(sound->bytes() == 3 * 2 * part * sizeof(float));
    REQUIRE(sound->hold(part, 2 * part));
    CHECK(sound->channel(0)[part + 5] == static_cast<float>(part + 5));
    CHECK(sound->channel(1)[2 * part - 1] == -static_cast<float>(2 * part - 1));
    sound->release(part, 2 * part);

    // The end of it is no whole part; and beyond it there is nothing to hold.
    sound->hold_now(5 * part, 9 * part);
    CHECK(sound->channel(0).back() == static_cast<float>(5 * part + 99));
    sound->release(5 * part, 9 * part);
}

TEST_CASE("What nobody asks for goes again, but not while it is held", "[engine][DSK-2][DSK-5]")
{
    const auto sound = std::make_shared<const DiskSound>(std::make_shared<const Counting>(4 * part));
    DiskReader reader;
    reader.add(sound);
    sound->hold_now(0, part);
    sound->want(part, 2 * part, false);
    REQUIRE(comes([&] { return holds_and_lets_go(*sound, 0, 2 * part); }));
    REQUIRE(sound->bytes() == 2 * 2 * part * sizeof(float));
    std::this_thread::sleep_for(DiskReader::stays / 2);
    CHECK(holds_and_lets_go(*sound, 0, 2 * part));
    CHECK(comes([&] {
        return sound->bytes() == 2 * part * sizeof(float);
    }));
    std::this_thread::sleep_for(std::chrono::milliseconds(1'500));
    CHECK(sound->channel(0)[part - 1] == static_cast<float>(part - 1));
    CHECK_FALSE(sound->hold(part, 2 * part));
    sound->release(0, part);
    CHECK(comes([&] { return sound->bytes() == 0; }));
    // It comes again as it was.
    sound->hold_now(part, 2 * part);
    CHECK(sound->channel(1)[part + 1] == -static_cast<float>(part + 1));
    sound->release(part, 2 * part);
}

TEST_CASE("A drive that stands still holds up no sound but its own", "[engine][DSK-5]")
{
    const auto stuck = std::make_shared<Counting>(4 * part);
    const auto fine = std::make_shared<const DiskSound>(std::make_shared<const Counting>(4 * part));
    const auto sound = std::make_shared<const DiskSound>(stuck);
    DiskReader reader;
    reader.add(sound);
    reader.add(fine);
    stuck->stands_still = true;
    sound->want(0, 4 * part, true);
    CHECK(comes([&] { return stuck->reads == 1; }));
    fine->want(0, 4 * part, false);
    CHECK(comes([&] { return holds_and_lets_go(*fine, 0, 4 * part); }));
    CHECK_FALSE(sound->hold(0, 1));
    stuck->stands_still = false;
    CHECK(comes([&] { return holds_and_lets_go(*sound, 0, 4 * part); }));
}

TEST_CASE("A sound whose file is gone says so, and keeps what is there", "[engine][DSK-7]")
{
    const auto source = std::make_shared<Counting>(4 * part);
    const auto sound = std::make_shared<const DiskSound>(source);
    DiskReader reader;
    reader.add(sound);
    sound->hold_now(0, part);
    source->gone = true;
    CHECK_FALSE(sound->failed());
    sound->want(part, 2 * part, true);
    CHECK(comes([&] { return sound->failed(); }));
    CHECK(sound->failure() == "\"long.wav\" is gone.");
    CHECK(sound->channel(0)[1] == 1.0F);
    CHECK_THROWS_AS(sound->hold_now(0, 3 * part), AudioFileError);
    sound->release(0, part);
}

TEST_CASE("An export has all it asked for", "[engine][DSK-8]")
{
    const auto sound = std::make_shared<const DiskSound>(std::make_shared<const Counting>(9 * part));
    DiskReader reader;
    reader.add(sound);
    sound->want(0, part, true);
    sound->want(3 * part, 9 * part, false);
    reader.bring_all();
    CHECK(holds_and_lets_go(*sound, 0, part));
    CHECK(holds_and_lets_go(*sound, 3 * part, 9 * part));
}

TEST_CASE("Samples are right for whoever holds them while parts come and go", "[engine][DSK-5][RT-1]")
{
    const auto sound = std::make_shared<const DiskSound>(std::make_shared<const Counting>(40 * part));
    DiskReader reader;
    reader.add(sound);
    std::atomic<int> wrong{0};
    std::atomic<int> right{0};
    const auto plays = [&](unsigned seed) {
        std::mt19937 random(seed);
        for (int n = 0; n < 3'000; ++n) {
            const std::size_t first = random() % (38 * part);
            const std::size_t end = first + 1 + random() % part;
            sound->want(first, end, n % 2 == 0);
            if (n % 8 == 0) {
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
            if (sound->hold(first, end)) {
                const bool good = sound->channel(0)[first] == static_cast<float>(first)
                                  && sound->channel(1)[end - 1] == -static_cast<float>(end - 1);
                ++(good ? right : wrong);
                sound->release(first, end);
            }
        }
    };
    std::vector<std::thread> threads;
    for (unsigned n = 0; n < 3; ++n) {
        threads.emplace_back(plays, n);
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    CHECK(wrong == 0);
    CHECK(right > 100);
}
