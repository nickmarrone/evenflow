// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording sound into files (REC-26), whatever the disk does meanwhile (REC-29, REC-30,
// REC-31): a disk of the test's own is slow, stands still, fills up and fails (TEST-19).

#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/recorder_disk.hpp>
#include <evenflow/engine/sound_recorder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using namespace std::chrono_literals;
using DiskState = SoundRecorder::DiskState;

namespace {

// The computer's disk, but for what the test does to it.
class TestDisk final : public RecorderDisk {
public:
    // Every call waits until it goes on again.
    void stand_still()
    {
        const std::scoped_lock lock(mutex_);
        still_ = true;
    }
    void go_on()
    {
        {
            const std::scoped_lock lock(mutex_);
            still_ = false;
        }
        moves_.notify_all();
    }
    std::atomic<bool> fails{false};
    std::atomic<std::uint64_t> free{std::numeric_limits<std::uint64_t>::max()};
    std::atomic<std::uint64_t> made{0}; // files

    std::unique_ptr<RecorderFile> create(const std::filesystem::path& file) override
    {
        wait();
        if (fails) {
            return nullptr;
        }
        auto real = real_.create(file);
        if (real == nullptr) {
            return nullptr;
        }
        ++made;
        return std::make_unique<File>(*this, std::move(real));
    }
    std::uint64_t room(const std::filesystem::path&) override
    {
        wait();
        return free;
    }

private:
    class File final : public RecorderFile {
    public:
        File(TestDisk& disk, std::unique_ptr<RecorderFile> real)
            : disk_(disk), real_(std::move(real))
        {
        }
        bool write(std::uint64_t at, std::span<const char> bytes) override
        {
            disk_.wait();
            if (disk_.fails) {
                // Half of it is there all the same.
                static_cast<void>(real_->write(at, bytes.first(bytes.size() / 2)));
                return false;
            }
            return real_->write(at, bytes);
        }
        bool flush() override
        {
            disk_.wait();
            return !disk_.fails && real_->flush();
        }

    private:
        TestDisk& disk_;
        std::unique_ptr<RecorderFile> real_;
    };

    void wait()
    {
        std::unique_lock lock(mutex_);
        moves_.wait(lock, [this] { return !still_; });
    }

    FileSystemDisk real_;
    std::mutex mutex_;
    std::condition_variable moves_;
    bool still_ = false;
};

RecorderLimits quick()
{
    RecorderLimits limits;
    limits.round = 2ms;
    limits.again = 5ms;
    limits.flush = 10ms;
    limits.last_wait = 50ms;
    return limits;
}

// Any sample of any input: no two near each other are alike.
float sample_of(std::size_t input, std::size_t side, std::size_t frame)
{
    return static_cast<float>((frame * 31 + input * 1009 + side * 17) % 65'521) / 65'536.0F;
}

struct Take {
    std::shared_ptr<RecordedSound> sound;
    std::size_t input = 0;
    std::size_t fed = 0;
};

void feed(SoundRecorder& recorder, Take& take, std::size_t frames, std::size_t block = 512)
{
    std::array<std::vector<float>, 2> sides{std::vector<float>(block), std::vector<float>(block)};
    for (std::size_t done = 0; done < frames;) {
        const std::size_t count = std::min(block, frames - done);
        for (std::size_t side = 0; side < take.sound->channels(); ++side) {
            for (std::size_t n = 0; n < count; ++n) {
                sides[side][n] = sample_of(take.input, side, take.fed + n);
            }
        }
        recorder.write(*take.sound, sides[0].data(), sides[1].data(), count);
        take.fed += count;
        done += count;
    }
}

bool wait_for(const std::function<bool()>& what)
{
    const auto deadline = std::chrono::steady_clock::now() + 20s;
    while (!what()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

// The first frame of the file that is not what was fed, or nothing amiss: its length.
std::size_t right_up_to(const std::filesystem::path& file, std::size_t input,
                        std::uint32_t channels)
{
    const AudioData audio = read_audio_file(file);
    REQUIRE(audio.channel_count() == channels);
    for (std::size_t n = 0; n < audio.frames(); ++n) {
        for (std::size_t side = 0; side < channels; ++side) {
            if (audio.channel(side)[n] != sample_of(input, side, n)) {
                return n;
            }
        }
    }
    return audio.frames();
}

} // namespace

TEST_CASE("Sound is recorded into WAV files of 32-bit floats", "[engine][REC-26]")
{
    const TempFolder folder;
    FileSystemDisk disk;
    const std::uint32_t channels = GENERATE(1U, 2U);
    const std::size_t block = GENERATE(16U, 441U, 4096U);
    CAPTURE(channels, block);
    const auto file = folder.path() / "media" / "Bass 1.wav";
    {
        SoundRecorder recorder(disk, 44'100, quick());
        Take take{.sound = recorder.begin(file, channels)};
        REQUIRE(take.sound);
        feed(recorder, take, 50'000, block);
        CHECK(take.sound->frames() == 50'000);
        CHECK_FALSE(take.sound->ended());
        recorder.end(*take.sound);
        feed(recorder, take, 1000); // too late
        CHECK(take.sound->ended());
        CHECK(take.sound->frames() == 50'000);
        REQUIRE(wait_for([&] { return take.sound->finished(); }));
        CHECK(take.sound->written() == 50'000);
        CHECK_FALSE(take.sound->cut_short());
        CHECK(recorder.disk_state() == DiskState::keeps_up);
    }
    CHECK(read_audio_file(file).sample_rate() == 44'100);
    CHECK(right_up_to(file, 0, channels) == 50'000);
}

TEST_CASE("What is no number is recorded as silence, and levels above 0 dBFS as they are",
          "[engine][REC-26]")
{
    const TempFolder folder;
    FileSystemDisk disk;
    SoundRecorder recorder(disk, 48'000, quick());
    const auto sound = recorder.begin(folder.path() / "a.wav", 2);
    const std::vector<float> left{std::numeric_limits<float>::quiet_NaN(), 3.5F,
                                  -std::numeric_limits<float>::infinity()};
    recorder.write(*sound, left.data(), nullptr, left.size());
    recorder.end(*sound);
    REQUIRE(wait_for([&] { return sound->finished(); }));
    const AudioData audio = read_audio_file(sound->file());
    REQUIRE(audio.frames() == 3);
    CHECK(audio.channel(0)[0] == 0.0F);
    CHECK(audio.channel(0)[1] == 3.5F);
    CHECK(audio.channel(0)[2] == 0.0F);
    CHECK(audio.channel(1)[1] == 0.0F);
}

TEST_CASE("A file can be read while it is recorded, and goes on as RF64 where it is long",
          "[engine][REC-26]")
{
    const TempFolder folder;
    FileSystemDisk disk;
    RecorderLimits limits = quick();
    limits.riff = 200'000;
    SoundRecorder recorder(disk, 48'000, limits);
    Take take{.sound = recorder.begin(folder.path() / "long.wav", 2)};
    const auto tag = [&] {
        std::array<char, 4> four{};
        std::ifstream(take.sound->file(), std::ios::binary).read(four.data(), four.size());
        return std::string(four.data(), four.size());
    };
    // Nothing that is there is wrong, though it was never finished.
    feed(recorder, take, 20'000);
    REQUIRE(wait_for([&] { return take.sound->written() > 15'000; }));
    REQUIRE(wait_for([&] {
        return right_up_to(take.sound->file(), 0, 2) == take.sound->written();
    }));
    CHECK(tag() == "RIFF");
    feed(recorder, take, 60'000);
    REQUIRE(wait_for([&] { return take.sound->written() > 75'000; }));
    REQUIRE(wait_for([&] {
        return right_up_to(take.sound->file(), 0, 2) == take.sound->written();
    }));
    CHECK(tag() == "RF64");
    recorder.end(*take.sound);
    REQUIRE(wait_for([&] { return take.sound->finished(); }));
    CHECK(right_up_to(take.sound->file(), 0, 2) == 80'000);
}

TEST_CASE("A disk that stands still for 10 s costs 32 inputs nothing",
          "[engine][REC-29][REC-30][TEST-19][scenario-50]")
{
    const TempFolder folder;
    TestDisk disk;
    RecorderLimits limits = quick();
    // No more than there is from the start: nothing is owed to the memory that is added.
    limits.memory = 0;
    for (std::uint32_t n = 0; n < 32; ++n) {
        limits.memory += (static_cast<std::size_t>(480'000) * (n % 2 + 1) / 8160 + 4) * 32'768;
    }
    SoundRecorder recorder(disk, 48'000, limits);
    std::vector<Take> takes;
    for (std::uint32_t n = 0; n < 32; ++n) {
        takes.push_back({.sound = recorder.begin(folder.path() / (std::to_string(n) + ".wav"),
                                                 n % 2 + 1),
                         .input = n});
        REQUIRE(takes.back().sound);
    }
    disk.stand_still();
    for (int part = 0; part < 10; ++part) {
        for (Take& take : takes) {
            feed(recorder, take, 48'000);
        }
    }
    CHECK(wait_for([&] { return recorder.disk_state() == DiskState::behind; }));
    disk.go_on();
    CHECK(wait_for([&] { return recorder.disk_state() == DiskState::keeps_up; }));
    for (Take& take : takes) {
        feed(recorder, take, 1000);
        recorder.end(*take.sound);
    }
    for (const Take& take : takes) {
        REQUIRE(wait_for([&] { return take.sound->finished(); }));
        CHECK_FALSE(take.sound->cut_short());
        CHECK(right_up_to(take.sound->file(), take.input, take.sound->channels()) == 481'000);
    }
}

TEST_CASE("The store grows while the disk stands still, and only where it is full the sounds end",
          "[engine][REC-30][TEST-19]")
{
    const TempFolder folder;
    TestDisk disk;
    RecorderLimits limits = quick();
    limits.seconds = 0.5;
    limits.memory = 100 * 32'768; // some 8 s of a stereo sound
    SoundRecorder recorder(disk, 48'000, limits);
    Take one{.sound = recorder.begin(folder.path() / "1.wav", 2), .input = 1};
    Take two{.sound = recorder.begin(folder.path() / "2.wav", 2), .input = 2};
    disk.stand_still();
    const auto feed_both = [&](int tenths) {
        for (int n = 0; n < tenths; ++n) {
            feed(recorder, one, 4800);
            feed(recorder, two, 4800);
            std::this_thread::sleep_for(5ms); // the store has this long to grow
        }
    };
    feed_both(30);
    CHECK_FALSE(one.sound->ended());
    CHECK_FALSE(two.sound->ended());
    CHECK(recorder.disk_state() == DiskState::behind);
    feed_both(30);
    CHECK(one.sound->ended());
    CHECK(two.sound->ended());
    CHECK(one.sound->cut_short());
    CHECK(two.sound->cut_short());
    CHECK(one.sound->frames() > 3 * 48'000);
    CHECK(one.sound->frames() < 5 * 48'000);

    // All up to then is kept, and after that there is room again.
    disk.go_on();
    for (const Take* const take : {&one, &two}) {
        REQUIRE(wait_for([&] { return take->sound->finished(); }));
        CHECK(right_up_to(take->sound->file(), take->input, 2) == take->sound->frames());
    }
    Take three{.sound = recorder.begin(folder.path() / "3.wav", 1), .input = 3};
    REQUIRE(three.sound);
    feed(recorder, three, 10'000);
    CHECK_FALSE(three.sound->ended());
    recorder.end(*three.sound);
    REQUIRE(wait_for([&] { return three.sound->finished(); }));
    CHECK(right_up_to(three.sound->file(), 3, 1) == 10'000);
}

TEST_CASE("Once a sound is finished, the room it had in memory is there for the next",
          "[engine][REC-30][TEST-19]")
{
    const TempFolder folder;
    TestDisk disk;
    RecorderLimits limits = quick();
    limits.memory = 4 * 32'768; // what one sound takes from the start
    SoundRecorder recorder(disk, 48'000, limits);
    for (int n = 0; n < 200; ++n) {
        const auto sound = recorder.begin(folder.path() / (std::to_string(n) + ".wav"), 1);
        CAPTURE(n);
        REQUIRE(sound);
        recorder.end(*sound);
        while (!sound->finished()) {
            std::this_thread::yield();
        }
    }
}

TEST_CASE("Of a full or failing disk that takes sound again, nothing is missing",
          "[engine][REC-30][REC-31][TEST-19][scenario-50]")
{
    const TempFolder folder;
    TestDisk disk;
    SoundRecorder recorder(disk, 48'000, quick());
    const bool full = GENERATE(true, false);
    const bool from_the_start = GENERATE(true, false);
    CAPTURE(full, from_the_start);
    const auto breaks = [&](bool broken) {
        // 100 MB are left free.
        disk.free = full && broken ? 100'000'000 : std::uint64_t{100'000'000} + 50'000'000;
        disk.fails = !full && broken;
    };
    breaks(from_the_start);
    Take take{.sound = recorder.begin(folder.path() / "a.wav", 2)};
    feed(recorder, take, 30'000);
    if (!from_the_start) {
        REQUIRE(wait_for([&] { return take.sound->written() > 0; }));
        breaks(true);
    }
    feed(recorder, take, 60'000);
    CHECK(wait_for([&] {
        return recorder.disk_state() == (full ? DiskState::full : DiskState::failing);
    }));
    CHECK_FALSE(take.sound->ended());
    breaks(false);
    feed(recorder, take, 5000);
    CHECK(wait_for([&] { return recorder.disk_state() == DiskState::keeps_up; }));
    recorder.end(*take.sound);
    REQUIRE(wait_for([&] { return take.sound->finished(); }));
    CHECK(right_up_to(take.sound->file(), 0, 2) == 95'000);
}

TEST_CASE("The time that the disk has room for leaves 100 MB", "[engine][REC-31]")
{
    const TempFolder folder;
    TestDisk disk;
    const SoundRecorder recorder(disk, 48'000, quick());
    disk.free = 100'000'000 + 48'000ULL * 4 * 3 * 60;
    CHECK(recorder.seconds_left(folder.path(), 3) == Catch::Approx(60.0));
    disk.free = 99'000'000;
    CHECK(recorder.seconds_left(folder.path(), 3) == 0.0);
    // Of a folder that is not there yet, that of the disk it will be on.
    FileSystemDisk real;
    CHECK(real.room(folder.path() / "media") < std::numeric_limits<std::uint64_t>::max());
    CHECK(real.room(folder.path() / "media") > 0);
}

TEST_CASE("A recorder that goes away writes what it has, and never over another file",
          "[engine][REC-26][REC-29]")
{
    const TempFolder folder;
    TestDisk disk;
    const auto file = folder.path() / "a.wav";
    {
        SoundRecorder recorder(disk, 48'000, quick());
        Take take{.sound = recorder.begin(file, 1)};
        feed(recorder, take, 100'000);
        recorder.end(*take.sound);
    }
    CHECK(right_up_to(file, 0, 1) == 100'000);
    {
        SoundRecorder recorder(disk, 48'000, quick());
        Take take{.sound = recorder.begin(file, 1), .input = 5};
        feed(recorder, take, 1000);
        recorder.end(*take.sound);
        CHECK(wait_for([&] { return recorder.disk_state() == DiskState::failing; }));
    }
    CHECK(disk.made == 1);
    CHECK(right_up_to(file, 0, 1) == 100'000);
}
