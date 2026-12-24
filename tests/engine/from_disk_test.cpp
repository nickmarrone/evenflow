// SPDX-License-Identifier: AGPL-3.0-or-later

// Clips that are played from the disk (DSK-1 to DSK-8), beside the same clips in memory.
// The sounds themselves are in disk_sound_test.cpp.

#include "../support/arrange.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/disk_sound.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <thread>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using namespace evenflow::test::timeline;

namespace {

constexpr std::size_t second = 48'000;

std::shared_ptr<DecodeCache> cache_in(const TempFolder& folder)
{
    return std::make_shared<DecodeCache>(folder.path());
}

std::vector<std::vector<float>> render(const Project& project, std::uint32_t block, Tick from,
                                       std::size_t frames, std::optional<Tick> then = {})
{
    Engine engine;
    // With more of them which stretcher a track gets is a matter of chance, and what two of them
    // give can differ in the last bits.
    engine.set_render_threads(1);
    engine.transport().set_tempo(project.tempo());
    OfflineRenderer renderer(
        engine, {.sample_rate = 48'000.0, .max_block_frames = block, .output_channels = 2});
    engine.update(project);
    REQUIRE(engine.transport().locate(from));
    REQUIRE(engine.transport().play());
    std::vector<std::vector<float>> all = renderer.render(frames);
    if (then) {
        REQUIRE(engine.transport().locate(*then));
        const RenderedChannels more = renderer.render(frames);
        for (std::size_t c = 0; c < all.size(); ++c) {
            all[c].insert(all[c].end(), more[c].begin(), more[c].end());
        }
    }
    return all;
}

// 20 s of noise, each frame of which is its own; it comes only while it is let.
class Drive final : public SoundSource {
public:
    explicit Drive(std::size_t frames = 20 * second) : frames_(frames) {}
    [[nodiscard]] static float sample(std::size_t frame)
    {
        return 0.25F + 0.2F * static_cast<float>(std::sin(static_cast<double>(frame) * 0.003));
    }
    [[nodiscard]] std::uint32_t sample_rate() const noexcept override { return 48'000; }
    [[nodiscard]] std::size_t channel_count() const noexcept override { return 1; }
    [[nodiscard]] std::size_t frames() const noexcept override { return frames_; }
    void read(std::size_t first, std::size_t count, std::span<float* const> into) const override
    {
        while (stands_still) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        for (std::size_t n = 0; n < count; ++n) {
            into[0][n] = sample(first + n);
        }
    }
    std::atomic<bool> stands_still{false};

private:
    std::size_t frames_;
};

// The same, and knows whether anything was read from the part on that comes after a loop.
class Part final : public SoundSource {
public:
    static constexpr std::size_t next_part = 6 * DiskSound::part_frames;
    static constexpr std::size_t loop_end = next_part - 100;

    [[nodiscard]] std::uint32_t sample_rate() const noexcept override { return 48'000; }
    [[nodiscard]] std::size_t channel_count() const noexcept override { return 1; }
    [[nodiscard]] std::size_t frames() const noexcept override { return 20 * second; }
    void read(std::size_t first, std::size_t count, std::span<float* const> into) const override
    {
        if (first >= next_part) {
            read_past = true;
        }
        for (std::size_t n = 0; n < count; ++n) {
            into[0][n] = Drive::sample(first + n);
        }
    }
    mutable std::atomic<bool> read_past{false};
};

// A track whose one clip is played from a Drive, by a device that does not wait for it.
struct Live {
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = add_unity_track(project, "Audio");
    std::shared_ptr<Drive> drive = std::make_shared<Drive>();
    std::shared_ptr<DiskReader> reader = std::make_shared<DiskReader>();
    ClipId clip{};
    Engine engine;
    std::vector<float> heard;

    explicit Live(Tick at = 0)
    {
        TimelineClip placed =
            project.recorded_clip("media/drive.wav", std::make_shared<const AudioData>(drive, reader));
        placed.clip.audio()->end = 20 * second;
        clip = placed.id();
        project.place_clip(track, std::move(placed), at);
        engine.update(project);
        engine.prepare({.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2});
    }
    ~Live()
    {
        drive->stands_still = false;
        engine.release();
    }
    void run(std::size_t frames)
    {
        std::vector<float> left(480);
        std::vector<float> right(480);
        const std::array<float*, 2> outputs{left.data(), right.data()};
        for (std::size_t done = 0; done < frames; done += 480) {
            engine.process(AudioBlock{.inputs = {}, .outputs = outputs, .frames = 480});
            heard.insert(heard.end(), left.begin(), left.end());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    // The largest step from one frame heard to the next.
    [[nodiscard]] float steepest(std::size_t from, std::size_t to) const
    {
        float most = 0.0F;
        for (std::size_t n = from + 1; n < to; ++n) {
            most = std::max(most, std::abs(heard[n] - heard[n - 1]));
        }
        return most;
    }
};

} // namespace

TEST_CASE("Clips sound the same from the disk as from memory, bit for bit",
          "[engine][DSK-1][DSK-4][DSK-8][TEST-13]")
{
    const std::uint32_t file_rate = GENERATE(48'000U, 44'100U);
    const std::uint32_t block = GENERATE(128U, 1'000U);
    CAPTURE(file_rate, block);
    TempFolder folder;
    TempFolder cache;
    std::minstd_rand random(3);
    std::vector<std::vector<float>> noise(2);
    for (std::vector<float>& channel : noise) {
        for (std::uint32_t n = 0; n < 9 * file_rate; ++n) {
            channel.push_back(static_cast<float>(random() % 1'000) / 1'000.0F - 0.5F);
        }
    }
    {
        Project project(folder.path(), 8, {.cache = cache_in(cache)});
        project.set_launch_quantization(LaunchQuantization::none());
        TempFolder sources;
        const auto file = sources.write("noise.wav", float_wav_file(file_rate, noise));
        for (int kind = 0; kind < 8; ++kind) {
            const TrackId track = project.add_audio_track("Track");
            const ClipId source = project.import_audio_clip(track, 0, file, true).id;
            project.set_clip_anchors(source, {{.sample = 0, .tick = 0},
                                              {.sample = 4 * file_rate + 77, .tick = 2 * bar},
                                              {.sample = 9 * file_rate, .tick = 4 * bar + quarter}});
            project.set_clip_loop(source, false);
            const auto place = [&](Tick at) {
                return copy_to_timeline(project, source, track, at);
            };
            project.set_clip_stretch(source, kind != 0 && kind != 1);
            if (kind >= 2) {
                project.set_clip_stretch_mode(source, kind % 2 == 0 ? StretchMode::repitch
                                                                    : StretchMode::high_quality);
                project.set_clip_tick_region(source, quarter / 2, 4 * bar);
            } else {
                project.set_clip_region(source, 1'234, 8 * file_rate);
            }
            if (kind == 1 || kind == 6 || kind == 7) {
                project.reverse_clip(source);
            }
            if (kind == 4 || kind == 5) {
                project.set_clip_loop(source, true, bar, quarter);
            }
            place(kind * quarter / 3);
        }
        save_project(project);
    }
    const Project here = open_project(folder.path(), {.cache = cache_in(cache)});
    const Project there = open_project(
        folder.path(), {.cache = cache_in(cache),
                        .from_disk = {.reader = std::make_shared<DiskReader>(), .longer_than = 1.0}});
    REQUIRE(here.tracks()[0].slots[0].clip.audio()->audio->disk() == nullptr);
    REQUIRE(there.tracks()[0].slots[0].clip.audio()->audio->disk() != nullptr);
    const Tick from = GENERATE(Tick{0}, 2 * bar + 1'001);
    const auto memory = render(here, block, from, 5 * second, bar + quarter);
    const auto disk = render(there, block, from, 5 * second, bar + quarter);
    for (std::size_t c = 0; c < 2; ++c) {
        CHECK(first_difference(memory[c], disk[c]) == memory[c].size());
    }
    CHECK(std::ranges::any_of(memory[0], [](float sample) { return std::abs(sample) > 0.1F; }));
}

TEST_CASE("A long file is played from the disk, and is not read whole when it is opened",
          "[engine][DSK-1][DSK-4][TLN-13]")
{
    TempFolder folder;
    TempFolder cached;
    const std::filesystem::path file = folder.path() / "long.wav";
    write_file(file, float_wav_file(48'000, {std::vector<float>(3 * second, 0.25F)}));
    const auto cache = cache_in(cached);
    const auto reader = std::make_shared<DiskReader>();
    CHECK(cache->open(file, {})->disk() == nullptr);
    CHECK(cache->open(file, {.reader = reader, .longer_than = 3.0})->disk() == nullptr);
    const auto audio = cache->open(file, {.reader = reader, .longer_than = 2.9});
    REQUIRE(audio->disk() != nullptr);
    CHECK(audio->disk()->bytes() == 0);
    CHECK(audio->frames() == 3 * second);

    // Its hash is remembered until it changes.
    const std::string hash = cache->known_hash(file);
    CHECK(hash == DecodeCache::content_hash(file));
    CHECK(cache->known_hash(file) == hash);
    write_file(file, float_wav_file(48'000, {std::vector<float>(3 * second + 1, 0.5F)}));
    CHECK(cache->known_hash(file) == DecodeCache::content_hash(file));
}

TEST_CASE("Playback from the disk goes on without a gap, and its memory stays small",
          "[engine][DSK-2][DSK-6]")
{
    Live live;
    live.run(480);
    REQUIRE(live.engine.transport().play());
    live.run(12 * second);
    bool right = true;
    for (std::size_t n = 480; n < live.heard.size(); ++n) {
        right = right && std::abs(live.heard[n] - Drive::sample(n - 480)) < 1.0e-6F;
    }
    CHECK(right);
    const AudioData& audio = *live.project.track(live.track).timeline[0].clip.audio()->audio;
    CHECK(audio.disk()->bytes() < audio.frames() * sizeof(float) * 3 / 4);
}

TEST_CASE("A disk that is too slow silences its clip without a click, which then goes on in its place",
          "[engine][DSK-5]")
{
    Live live;
    live.run(480);
    REQUIRE(live.engine.transport().play());
    live.run(3 * second);
    live.drive->stands_still = true;
    live.run(6 * second); // more than was read ahead
    CHECK(live.heard.back() == 0.0F);
    live.drive->stands_still = false;
    live.run(2 * second);
    // It went on for the while that is read ahead, at least a second.
    bool right = true;
    for (std::size_t n = 480; n < 4 * second; ++n) {
        right = right && std::abs(live.heard[n] - Drive::sample(n - 480)) < 1.0e-6F;
    }
    CHECK(right);
    const std::size_t last = live.heard.size() - 1;
    CHECK(std::abs(live.heard[last] - Drive::sample(last - 480)) < 1.0e-6F);
    CHECK(live.steepest(480 + 1, live.heard.size()) < 0.02F);
}

TEST_CASE("A stretched loop does not need what comes after its end", "[engine][DSK-2][DSK-5]")
{
    TempFolder folder;
    Project project{folder.path()};
    const TrackId track = add_unity_track(project, "Audio");
    const auto part = std::make_shared<Part>();
    std::vector<float> samples(20 * second);
    for (std::size_t n = 0; n < samples.size(); ++n) {
        samples[n] = Drive::sample(n);
    }
    const auto play = [&](std::shared_ptr<const AudioData> audio) {
        Project copy = project;
        TimelineClip placed = copy.recorded_clip("media/part.wav", std::move(audio));
        placed.clip.audio()->end = 20 * second;
        const ClipId clip = copy.place_clip(track, std::move(placed), 0);
        copy.set_clip_stretch(clip, true);
        copy.set_clip_stretch_mode(clip, StretchMode::high_quality);
        copy.set_clip_anchors(clip, {{.sample = 0, .tick = 0},
                                     {.sample = Part::loop_end, .tick = bar}});
        copy.set_clip_tick_region(clip, 0, bar);
        copy.set_clip_loop(clip, true, 0, bar);
        set_timeline_length(copy, clip, 4 * bar);
        Engine engine;
        engine.prepare({.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2});
        engine.update(copy);
        // Its picture is made of all of it.
        const auto overview = copy.track(track).timeline[0].clip.audio()->overview;
        for (int wait = 0; wait < 5'000 && !overview->complete(); ++wait) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        part->read_past = false;
        std::vector<float> heard;
        std::vector<float> left(480);
        std::vector<float> right(480);
        const std::array<float*, 2> outputs{left.data(), right.data()};
        for (int block = 0; block < 700; ++block) {
            if (block == 50) {
                REQUIRE(engine.transport().play());
            }
            engine.process(AudioBlock{.inputs = {}, .outputs = outputs, .frames = 480});
            heard.insert(heard.end(), left.begin(), left.end());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        engine.release();
        return heard;
    };
    const auto disk = play(
        std::make_shared<const AudioData>(part, std::make_shared<DiskReader>()));
    CHECK_FALSE(part->read_past);
    const auto memory = play(std::make_shared<const AudioData>(
        std::uint32_t{48'000}, std::vector<std::vector<float>>{samples}));
    CHECK(first_difference(memory, disk) == memory.size());
}

TEST_CASE("A jump waits for the disk, but for no longer than half a second", "[engine][DSK-3][TR-15]")
{
    Live live;
    live.run(480);
    REQUIRE(live.engine.transport().play());
    live.run(2 * second);
    const Tick to = 4 * bar; // 8 s in
    const auto began = live.heard.size();
    SECTION("It comes in time")
    {
        REQUIRE(live.engine.transport().locate(to));
        live.run(second);
        const std::size_t end = live.heard.size() - 1;
        // Where it went over is what is heard late by less than half a second.
        const auto position = live.engine.transport().state().tick;
        CHECK(position > to + quarter);
        CHECK(live.steepest(began, end) < 0.02F);
        CHECK(live.heard[end] > 0.0F);
    }
    SECTION("It does not")
    {
        live.drive->stands_still = true;
        REQUIRE(live.engine.transport().locate(to));
        live.run(second);
        CHECK(live.engine.transport().state().tick > to + quarter / 2);
        CHECK(live.heard.back() == 0.0F);
        live.drive->stands_still = false;
        live.run(second / 2);
        CHECK(live.heard.back() > 0.0F);
        CHECK(live.steepest(began, live.heard.size()) < 0.02F);
    }
}
