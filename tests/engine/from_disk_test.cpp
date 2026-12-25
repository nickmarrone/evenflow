// SPDX-License-Identifier: AGPL-3.0-or-later

// Clips that are played from the disk (DSK-1 to DSK-8), beside the same clips in memory.
// The sounds themselves are in disk_sound_test.cpp.

#include "../support/arrange.hpp"
#include "timeline_rig.hpp"

#include <evenflow/app/undo_history.hpp>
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
// Long enough for what the transport stands at to come from the disk.
constexpr std::size_t lead_in = second;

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
        frames_read += count;
        while (stands_still) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(takes_ms));
        if (is_gone) {
            throw AudioFileError("the drive was pulled out");
        }
        for (std::size_t n = 0; n < count; ++n) {
            into[0][n] = sample(first + n);
        }
    }
    mutable std::atomic<std::size_t> frames_read{0};
    std::atomic<bool> stands_still{false};
    std::atomic<bool> is_gone{false};
    std::atomic<int> takes_ms{0}; // for each part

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

    explicit Live(bool in_slot = false)
    {
        TimelineClip placed =
            project.recorded_clip("media/drive.wav", std::make_shared<const AudioData>(drive, reader));
        placed.clip.audio()->end = 20 * second;
        clip = in_slot ? project.put_in_slot(track, 0, placed)
                       : project.place_clip(track, std::move(placed), 0);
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
          "[engine][DSK-1][DSK-4][DSK-8][AUD-65][TEST-13][scenario-52]")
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
        for (int kind = 0; kind < 11; ++kind) {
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
                project.set_clip_stretch_mode(source, kind >= 8       ? StretchMode::slices
                                                      : kind % 2 == 0 ? StretchMode::repitch
                                                                      : StretchMode::high_quality);
                project.set_clip_tick_region(source, quarter / 2, 4 * bar);
            } else {
                project.set_clip_region(source, 1'234, 8 * file_rate);
            }
            if (kind >= 9) {
                project.set_clip_slices(source, {.cut_at = CutAt::eighth, .length = 0.9});
                project.set_clip_transpose(source, kind == 9 ? 7 : -5);
            }
            if (kind == 1 || kind == 6 || kind == 7 || kind == 9) {
                project.reverse_clip(source);
            }
            if (kind == 4 || kind == 5 || kind == 10) {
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
          "[engine][DSK-2][DSK-6][scenario-52]")
{
    Live live;
    live.run(lead_in);
    REQUIRE(live.engine.transport().play());
    live.run(12 * second);
    bool right = true;
    for (std::size_t n = lead_in; n < live.heard.size(); ++n) {
        right = right && std::abs(live.heard[n] - Drive::sample(n - lead_in)) < 1.0e-6F;
    }
    CHECK(right);
    const AudioData& audio = *live.project.track(live.track).timeline[0].clip.audio()->audio;
    CHECK(audio.disk()->bytes() < audio.frames() * sizeof(float) * 3 / 4);
}

TEST_CASE("A disk that is too slow silences its clip without a click, which then goes on in its place",
          "[engine][DSK-5][TEST-19]")
{
    Live live;
    live.run(lead_in);
    REQUIRE(live.engine.transport().play());
    live.run(3 * second);
    live.drive->stands_still = true;
    live.run(6 * second); // more than was read ahead
    CHECK(live.heard.back() == 0.0F);
    live.drive->stands_still = false;
    live.run(2 * second);
    // It went on for the while that is read ahead, at least a second.
    bool right = true;
    for (std::size_t n = lead_in; n < lead_in + 4 * second; ++n) {
        right = right && std::abs(live.heard[n] - Drive::sample(n - lead_in)) < 1.0e-6F;
    }
    CHECK(right);
    const std::size_t last = live.heard.size() - 1;
    CHECK(std::abs(live.heard[last] - Drive::sample(last - lead_in)) < 1.0e-6F);
    CHECK(live.steepest(lead_in + 1, live.heard.size()) < 0.02F);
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
        // Its picture is made of all of it, and its transients are looked for in all of it.
        const AudioClip& of = *copy.track(track).timeline[0].clip.audio();
        for (int wait = 0; wait < 5'000
                           && !(of.overview->complete() && of.found_transients
                                && of.found_transients->complete());
             ++wait) {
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
    live.run(lead_in);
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

TEST_CASE("The return of a loop range and the next clip do not wait for a sluggish disk",
          "[engine][DSK-3][DSK-6]")
{
    // The clip starts 1 s in; what the range returns to is in its middle, so nothing holds it.
    Live live;
    TimelineClip second_one = live.project.recorded_clip(
        "media/drive.wav", live.project.track(live.track).timeline[0].clip.audio()->audio);
    second_one.clip.audio()->start = 12 * second;
    second_one.clip.audio()->end = 20 * second;
    live.project.place_clip(live.track, std::move(second_one), 5 * bar); // from 10 s
    live.project.set_loop_range({.start = 3 * bar, .end = 6 * bar});          // from 6 s to 12 s
    live.project.set_loops(true);
    live.engine.update(live.project);
    live.run(480);
    live.drive->takes_ms = 7; // a tenth of what a part lasts, at the speed of this test
    REQUIRE(live.engine.transport().locate(3 * bar + 2 * quarter)); // 7 s
    live.run(second);
    const std::size_t began = live.heard.size();
    REQUIRE(live.engine.transport().play());
    live.run(19 * second);
    bool right = true;
    std::size_t first_wrong = 0;
    for (std::size_t n = 0; began + n < live.heard.size(); ++n) {
        const std::size_t at = 6 * second + (second + n) % (6 * second);
        const std::size_t frame = at < 10 * second ? at : at + 2 * second;
        // On either side of where it goes over from one place to another there is a fade.
        const bool fades = std::ranges::any_of(
            std::array{6 * second, 10 * second, 12 * second},
            [at](std::size_t edge) { return at + 1'000 > edge && at < edge + 1'000; });
        if (!fades && n > 1'000 && right
            && std::abs(live.heard[began + n] - Drive::sample(frame)) > 1.0e-6F) {
            right = false;
            first_wrong = n;
        }
    }
    CAPTURE(first_wrong);
    CHECK(right);
    CHECK_FALSE(live.engine.pop_problem());
}

TEST_CASE("A nudge to what is not in memory goes over once it is there", "[engine][DSK-3][GRID-50]")
{
    Live live(true);
    live.project.set_launch_quantization({.grid = QuantizationGrid::one_bar});
    live.engine.update(live.project);
    live.run(480);
    REQUIRE(live.engine.launch_clip(live.track, live.clip));
    live.run(2 * second);
    const std::size_t began = 480;
    const std::size_t nudged = live.heard.size();
    const auto was = [&](std::size_t n) { return Drive::sample(n - began); };
    const auto is = [&](std::size_t n) { return Drive::sample(n - began + 8 * second); };
    const auto all = [&](std::size_t from, std::size_t to, const auto& expected) {
        for (std::size_t n = from; n < to; ++n) {
            if (std::abs(live.heard[n] - expected(n)) > 1.0e-6F) {
                return false;
            }
        }
        return true;
    };
    REQUIRE(all(began, nudged, was));
    live.drive->stands_still = true;
    REQUIRE(live.engine.nudge(live.track, 4));
    SECTION("It comes in time")
    {
        live.run(second / 5);
        // Until then it plays on as if nothing had been asked.
        CHECK(all(nudged, live.heard.size(), was));
        live.drive->stands_still = false;
        live.run(second);
        CHECK(all(live.heard.size() - second / 2, live.heard.size(), is));
        CHECK_FALSE(live.engine.pop_problem());
    }
    SECTION("It does not")
    {
        live.run(second);
        CHECK(all(nudged, nudged + second / 2, was));
        CHECK(live.heard.back() == 0.0F);
        const auto problem = live.engine.pop_problem();
        REQUIRE(problem);
        CHECK(problem->kind == ProblemKind::slow_disk);
        CHECK(problem->subject == static_cast<std::uint32_t>(live.track));
        live.drive->stands_still = false;
        live.run(second);
        CHECK(all(live.heard.size() - second / 2, live.heard.size(), is));
    }
    SECTION("It is nudged back meanwhile")
    {
        live.run(second / 5);
        REQUIRE(live.engine.nudge(live.track, -4));
        live.run(second / 5);
        CHECK(all(nudged, nudged + second / 5, was));
        CHECK(all(live.heard.size() - 960, live.heard.size(), was));
    }
    CHECK(live.steepest(began + 1, live.heard.size()) < 0.02F);
}

TEST_CASE("A file that cannot be read any more takes its clips offline, and the rest plays on",
          "[engine][DSK-7][AUD-50]")
{
    Live live;
    const TrackId other = add_unity_track(live.project, "Other");
    TimelineClip placed = live.project.recorded_clip(
        "media/other.wav", std::make_shared<const AudioData>(
                               48'000, std::vector<std::vector<float>>{
                                           std::vector<float>(10 * second, 0.25F)}));
    placed.clip.audio()->end = 10 * second;
    live.project.place_clip(other, std::move(placed), 0);
    live.engine.update(live.project);
    live.run(lead_in);
    REQUIRE(live.engine.transport().play());
    live.run(second);
    CHECK_FALSE(live.project.let_go_of_unreadable());
    live.drive->is_gone = true;
    live.run(5 * second);
    CHECK(live.heard.back() == 0.25F);
    CHECK(live.project.let_go_of_unreadable());
    const AudioClip& clip = *live.project.track(live.track).timeline[0].clip.audio();
    CHECK(clip.offline());
    REQUIRE(clip.fault);
    CHECK(clip.fault->message.find("the drive was pulled out") != std::string::npos);
    REQUIRE(live.project.offline_media().size() == 1);
    CHECK_FALSE(live.project.let_go_of_unreadable());
    live.engine.update(live.project);
    live.run(second / 10);
    CHECK(live.heard.back() == 0.25F);
}

TEST_CASE("Undoing a recording of an hour copies and reads no sound", "[engine][PRJ-53]")
{
    TempFolder folder;
    Project project{folder.path()};
    const TrackId track = add_unity_track(project, "Audio");
    Engine engine;
    engine.prepare({.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2});
    engine.update(project);
    evenflow::app::UndoHistory history{project};
    const auto drive = std::make_shared<Drive>(3'600 * second);
    const auto edit = [&](const char* name, const auto& make) {
        make();
        history.record(name);
        engine.update(project);
    };
    ClipId clip{};
    edit("Record", [&] {
        TimelineClip placed = project.recorded_clip(
            "media/hour.wav",
            std::make_shared<const AudioData>(drive, std::make_shared<DiskReader>()));
        placed.clip.audio()->end = 3'600 * second;
        clip = project.place_clip(track, std::move(placed), 0);
    });
    // What looks at it in the background reads it once.
    const AudioClip recorded = *project.track(track).timeline[0].clip.audio();
    for (int wait = 0; wait < 60'000 && !recorded.found_transients->complete(); ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(recorded.overview->complete());
    REQUIRE(recorded.found_transients->complete());
    drive->frames_read = 0;
    edit("Split", [&] { (void)project.split_clip(clip, 100 * bar); });
    edit("Reverse", [&] { project.reverse_clip(clip); });
    for (int again = 0; again < 3; ++again) {
        while (history.undo()) {
            engine.update(project);
        }
        CHECK(project.track(track).timeline.empty());
        while (history.redo()) {
            engine.update(project);
        }
    }
    CHECK(project.track(track).timeline.size() == 2);
    CHECK(drive->frames_read == 0);
    engine.release();
}
