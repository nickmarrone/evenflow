// SPDX-License-Identifier: AGPL-3.0-or-later

// The decode cache outside the Project (AUD-3), waveform overviews computed in
// the background (AUD-4), and importing the compressed formats into a Project
// (AUD-1, AUD-2).

#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/waveform_overview.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using evenflow::engine::AudioData;
using evenflow::engine::AudioFormat;
using evenflow::engine::BackgroundWorker;
using evenflow::engine::DecodeCache;
using evenflow::engine::Engine;
using evenflow::engine::MediaServices;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Peak;
using evenflow::engine::Project;
using evenflow::engine::read_audio_file;
using evenflow::engine::WaveformOverview;
using evenflow::test::Bytes;
using evenflow::test::float_wav_file;
using evenflow::test::read_file;
using evenflow::test::TempFolder;

namespace {

const fs::path fixtures{EVENFLOW_TEST_FIXTURES};

// Every file and folder under `root` with its size and modification time: a
// folder that was written to anywhere differs.
std::map<std::string, std::string> snapshot(const fs::path& root)
{
    std::map<std::string, std::string> entries;
    if (!fs::exists(root)) {
        return entries;
    }
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        const auto relative = fs::relative(entry.path(), root).generic_string();
        entries[relative] = entry.is_regular_file()
                                ? std::to_string(entry.file_size()) + "@"
                                      + std::to_string(static_cast<long long>(entry.last_write_time().time_since_epoch().count()))
                                : "folder";
    }
    return entries;
}

std::vector<fs::path> files_under(const fs::path& root)
{
    std::vector<fs::path> files;
    if (fs::exists(root)) {
        for (const auto& entry : fs::recursive_directory_iterator(root)) {
            if (entry.is_regular_file()) {
                files.push_back(entry.path());
            }
        }
    }
    return files;
}

// A closed gate for the worker thread: a task that waits on it keeps every
// later task from starting. Opens when destroyed, so a failing test never
// leaves the worker stuck.
class Gate {
public:
    Gate() : open_(promise_.get_future().share()) {}
    ~Gate() { open(); }
    void open()
    {
        if (!opened_) {
            opened_ = true;
            promise_.set_value();
        }
    }
    [[nodiscard]] std::function<void()> waiter() const
    {
        return [future = open_] { future.wait(); };
    }

private:
    std::promise<void> promise_;
    std::shared_future<void> open_;
    bool opened_ = false;
};

template <typename Condition>
bool eventually(Condition condition)
{
    for (int i = 0; i < 1000; ++i) { // up to 10 s
        if (condition()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return condition();
}

} // namespace

TEST_CASE("The content hash is the SHA-256 of the file's bytes", "[engine][AUD-3]")
{
    TempFolder folder;
    Bytes abc{'a', 'b', 'c'};
    CHECK(DecodeCache::content_hash(folder.write("abc.bin", abc))
          == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(DecodeCache::content_hash(folder.write("empty.bin", Bytes{}))
          == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    // Longer than a block, and not a whole number of blocks.
    Bytes million(1'000'000, 'a');
    CHECK(DecodeCache::content_hash(folder.write("million.bin", million))
          == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    CHECK_THROWS_AS(DecodeCache::content_hash(folder.path() / "missing"), evenflow::engine::AudioFileError);
}

TEST_CASE("The default cache folder is not inside any Project", "[engine][AUD-3]")
{
    const fs::path folder = DecodeCache::default_folder();
    CHECK(folder.is_absolute());
    CHECK(folder.generic_string().find("venflow") != std::string::npos);
}

TEST_CASE("A compressed file is decoded once and then read from the cache", "[engine][AUD-3]")
{
    TempFolder cache_folder;
    TempFolder sources;
    const DecodeCache cache(cache_folder.path() / "cache");
    const auto file = sources.write("tone.mp3", read_file(fixtures / "tone.mp3"));

    const AudioData first = cache.load(file);
    CHECK(first.sample_rate() == 22050);
    const auto entries = files_under(cache_folder.path());
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].filename().string()
          == DecodeCache::content_hash(file) + ".f32");

    SECTION("a second load reads the stored entry, not the file")
    {
        // Put recognisable audio in the entry: if load() returns it, load()
        // did not decode the file again.
        const AudioData marker(44100, {std::vector<float>{0.25f, -0.25f, 0.5f}});
        // The entry is "EVDC", version 1, rate, channels, frames, samples.
        Bytes entry;
        for (const char c : std::string("EVDC")) {
            entry.push_back(static_cast<std::uint8_t>(c));
        }
        evenflow::test::append_u32(entry, 1);
        evenflow::test::append_u32(entry, 44100);
        evenflow::test::append_u32(entry, 1);
        evenflow::test::append_u32(entry, 3);
        evenflow::test::append_u32(entry, 0);
        evenflow::test::append_f32(entry, 0.25f);
        evenflow::test::append_f32(entry, -0.25f);
        evenflow::test::append_f32(entry, 0.5f);
        evenflow::test::write_file(entries[0], entry);

        const AudioData second = cache.load(file);
        CHECK(second.sample_rate() == 44100);
        REQUIRE(second.frames() == 3);
        CHECK(second.channel(0)[2] == 0.5f);
    }
    SECTION("the same content under another name and place hits the same entry")
    {
        const auto copy = sources.write("renamed.bin", read_file(fixtures / "tone.mp3"));
        const AudioData second = cache.load(copy);
        CHECK(files_under(cache_folder.path()).size() == 1);
        REQUIRE(second.frames() == first.frames());
        CHECK(std::equal(second.channel(0).begin(), second.channel(0).end(), first.channel(0).begin()));
    }
    SECTION("a damaged entry is decoded again and replaced")
    {
        evenflow::test::write_file(entries[0], Bytes{'x', 'y'});
        const AudioData second = cache.load(file);
        CHECK(second.frames() == first.frames());
        CHECK(fs::file_size(entries[0]) > 100);
    }
    SECTION("different content is a different entry")
    {
        (void)cache.load(sources.write("tone.flac", read_file(fixtures / "tone.flac")));
        CHECK(files_under(cache_folder.path()).size() == 2);
    }
}

TEST_CASE("Evenflow never writes beside a file it imports", "[engine][AUD-3]")
{
    TempFolder cache_folder;
    TempFolder sources;
    TempFolder project_folder;
    const MediaServices services{.cache = std::make_shared<DecodeCache>(cache_folder.path()),
                                 .worker = std::make_shared<BackgroundWorker>()};
    Project project(project_folder.path(), 8, services);
    const auto track = project.add_audio_track("Audio 1");

    const std::vector<std::string> names{"tone.mp3", "tone.flac", "tone.ogg"};
    for (const auto& name : names) {
        (void)sources.write(name, read_file(fixtures / name));
    }
    const auto before = snapshot(sources.path());
    REQUIRE(before.size() == 3);

    std::size_t scene = 0;
    for (const auto& name : names) {
        (void)project.import_audio_clip(track, scene++, sources.path() / name);
    }
    // The overviews are made in the background and cached too: wait for all.
    REQUIRE(eventually([&] {
        return std::all_of(project.tracks()[0].slots.begin(), project.tracks()[0].slots.begin() + 3,
                           [](const auto& slot) { return slot.clip.audio()->overview->complete(); });
    }));
    // Wait for the cache entries of the overviews as well, which are written
    // right after the overview completes.
    REQUIRE(eventually([&] { return files_under(cache_folder.path() / "overview").size() == 3; }));

    CHECK(snapshot(sources.path()) == before);
    // The decoded audio and the overviews are under the cache folder.
    CHECK(files_under(cache_folder.path() / "decoded").size() == 3);
    // The Project got the original files and nothing else.
    CHECK(files_under(project_folder.path()).size() == 3);
}

TEST_CASE("WAV and AIFF files are read directly, with nothing cached", "[engine][AUD-3]")
{
    TempFolder cache_folder;
    TempFolder sources;
    const DecodeCache cache(cache_folder.path() / "cache");
    const auto file = sources.write("a.wav", float_wav_file(44100, {std::vector<float>(100, 0.5f)}));
    CHECK(cache.load(file).frames() == 100);
    CHECK_FALSE(fs::exists(cache_folder.path() / "cache"));
}

TEST_CASE("An unusable cache folder never stops a file from loading", "[engine][AUD-3]")
{
    TempFolder sources;
    TempFolder holder;
    // A file where the cache folder should be.
    const auto blocker = holder.write("cache", Bytes{'x'});
    const DecodeCache cache(blocker);
    CHECK(cache.load(sources.write("tone.flac", read_file(fixtures / "tone.flac"))).frames() == 2205);
}

TEST_CASE("A waveform overview holds the peaks of each stretch of frames", "[engine][AUD-4]")
{
    std::vector<float> left(600);
    std::vector<float> right(600);
    for (std::size_t n = 0; n < left.size(); ++n) {
        left[n] = static_cast<float>(n) / 1000.0f;
        right[n] = -left[n];
    }
    const AudioData audio(44100, {left, right});
    WaveformOverview overview(2, audio.frames());

    CHECK(overview.peak_count() == 3); // 256 + 256 + 88 frames
    CHECK(overview.ready() == 0);
    CHECK_FALSE(overview.complete());

    overview.compute(audio);
    REQUIRE(overview.complete());
    CHECK(overview.peak(0, 0) == Peak{0.0f, 255.0f / 1000.0f});
    CHECK(overview.peak(0, 2) == Peak{512.0f / 1000.0f, 599.0f / 1000.0f});
    CHECK(overview.peak(1, 1) == Peak{-511.0f / 1000.0f, -256.0f / 1000.0f});
}

TEST_CASE("An overview can be stored in the cache and restored", "[engine][AUD-3][AUD-4]")
{
    TempFolder cache_folder;
    const DecodeCache cache(cache_folder.path());
    const AudioData audio(44100, {std::vector<float>(1000, 0.5f)});
    WaveformOverview made(1, audio.frames());
    made.compute(audio);

    WaveformOverview restored(1, audio.frames());
    CHECK_FALSE(cache.load_overview("abc", restored));
    cache.store_overview("abc", made);
    REQUIRE(cache.load_overview("abc", restored));
    CHECK(restored.complete());
    CHECK(restored.peaks() == made.peaks());

    // An entry for a different length or channel count is not used.
    WaveformOverview other(2, audio.frames());
    CHECK_FALSE(cache.load_overview("abc", other));
}

TEST_CASE("Each format imports into the Project and plays", "[engine][AUD-1][AUD-2]")
{
    const auto name = GENERATE("tone.flac", "tone.ogg", "tone.mp3");
    CAPTURE(name);
    TempFolder cache_folder;
    TempFolder sources;
    TempFolder project_folder;
    const MediaServices services{.cache = std::make_shared<DecodeCache>(cache_folder.path()),
                                 .worker = std::make_shared<BackgroundWorker>()};
    Project project(project_folder.path(), 8, services);
    const auto track = project.add_audio_track("Audio 1");
    const auto file = sources.write(name, read_file(fixtures / name));

    const auto& clip = project.import_audio_clip(track, 0, file);
    CHECK(clip.file == fs::path("media") / name);
    CHECK(fs::exists(project_folder.path() / clip.file));
    CHECK(clip.audio->sample_rate() == 22050);
    const auto id = clip.id;

    // Played by a 48 kHz device, so the conversion runs too.
    Engine engine;
    const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = 256, .output_channels = 2};
    OfflineRenderer renderer(engine, format);
    engine.update(project);
    REQUIRE(engine.launch_clip(track, id));
    const auto out = renderer.render(4000);
    float loudest = 0.0f;
    for (const float sample : out[0]) {
        loudest = std::max(loudest, std::abs(sample));
    }
    CHECK(loudest > 0.3f);
    CHECK(loudest < 0.6f);
}

TEST_CASE("A clip can launch before its overview is finished", "[engine][AUD-4]")
{
    TempFolder cache_folder;
    TempFolder sources;
    TempFolder project_folder;
    const auto worker = std::make_shared<BackgroundWorker>();
    // Declared after the worker, so it opens before the worker is destroyed.
    Gate gate;
    worker->post(gate.waiter()); // the worker is busy: no overview can start

    const MediaServices services{.cache = std::make_shared<DecodeCache>(cache_folder.path()),
                                 .worker = worker};
    Project project(project_folder.path(), 8, services);
    const auto track = project.add_audio_track("Audio 1");
    const auto& clip = project.import_audio_clip(
        track, 0, sources.write("tone.mp3", read_file(fixtures / "tone.mp3")));
    const auto id = clip.id;
    const auto overview = clip.overview;
    REQUIRE(overview != nullptr);
    CHECK(overview->ready() == 0);

    Engine engine;
    const AudioFormat format{.sample_rate = 22050.0, .max_block_frames = 128, .output_channels = 2};
    OfflineRenderer renderer(engine, format);
    engine.update(project);
    REQUIRE(engine.launch_clip(track, id));
    const auto out = renderer.render(1000);

    // The clip plays, and the overview is still not there.
    float loudest = 0.0f;
    for (const float sample : out[0]) {
        loudest = std::max(loudest, std::abs(sample));
    }
    CHECK(loudest > 0.3f);
    CHECK(engine.playback(track).clip == id);
    CHECK(overview->ready() == 0);
    CHECK_FALSE(overview->complete());

    // Then it fills in.
    gate.open();
    REQUIRE(eventually([&] { return overview->complete(); }));
    WaveformOverview expected(clip.audio->channel_count(), clip.audio->frames());
    expected.compute(*clip.audio);
    CHECK(overview->peak_count() == expected.peak_count());
    for (std::size_t i = 0; i < expected.peak_count(); ++i) {
        REQUIRE(overview->peak(0, i) == expected.peak(0, i));
    }
}

TEST_CASE("The overview of a file seen before comes from the cache", "[engine][AUD-3][AUD-4]")
{
    TempFolder cache_folder;
    TempFolder sources;
    const auto file = sources.write("tone.flac", read_file(fixtures / "tone.flac"));
    const auto cache = std::make_shared<DecodeCache>(cache_folder.path());

    {
        TempFolder project_folder;
        Project first(project_folder.path(), 8, MediaServices{.cache = cache});
        const auto track = first.add_audio_track("Audio 1");
        const auto overview = first.import_audio_clip(track, 0, file).overview;
        REQUIRE(eventually([&] { return overview->complete(); }));
        REQUIRE(eventually([&] { return files_under(cache_folder.path() / "overview").size() == 1; }));
    }

    // Put a recognisable overview in the entry: the second Project's overview
    // is that one only if it came from the cache and was not computed again.
    const AudioData marker_audio(22050, {std::vector<float>(2205, 0.9f)});
    WaveformOverview marker(1, 2205);
    marker.compute(marker_audio);
    cache->store_overview(DecodeCache::content_hash(file), marker);

    TempFolder project_folder;
    Project second(project_folder.path(), 8, MediaServices{.cache = cache});
    const auto track = second.add_audio_track("Audio 1");
    const auto overview = second.import_audio_clip(track, 0, file).overview;
    REQUIRE(eventually([&] { return overview->complete(); }));
    CHECK(overview->peak(0, 0) == Peak{0.9f, 0.9f});
}
