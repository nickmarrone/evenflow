// SPDX-License-Identifier: AGPL-3.0-or-later

// Sounds of ten minutes. PERF-15: 64 tracks play them stretched from the disk. PERF-16: what 40
// of them take of memory, and how long a Project with them takes to open. PERF-17: how long it
// takes to find the transients and the tempo of one, and that it costs no dropout.

#include "benchmark.hpp"
#include "disk_files.hpp"
#include "paced_playback.hpp"
#include "projects.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/beats.hpp>
#include <evenflow/engine/disk_sound.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/transients.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef __linux__
#include <malloc.h>
#include <unistd.h>
#endif

namespace evenflow::benchmark {

namespace {

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point begin)
{
    return std::chrono::duration<double>(Clock::now() - begin).count();
}

// A loop, again and again for so long.
void write_long_file(const std::filesystem::path& path, double bpm, unsigned variant,
                     std::uint32_t seconds)
{
    constexpr std::uint32_t rate = 48'000;
    constexpr std::uint32_t frame_bytes = 4;
    const test::Bytes loop = loop_file(rate, bpm, 16, variant);
    test::Bytes head = test::wav_file({.sample_rate = rate}, {});
    const auto body = loop.begin() + static_cast<std::ptrdiff_t>(head.size());
    const std::uint32_t bytes = seconds * rate * frame_bytes;
    const auto put = [&head](std::size_t at, std::uint32_t number) {
        for (std::size_t n = 0; n < 4; ++n) {
            head[at + n] = static_cast<std::uint8_t>((number >> (8 * n)) & 0xFFU);
        }
    };
    put(4, static_cast<std::uint32_t>(head.size()) - 8 + bytes);
    put(head.size() - 4, bytes);
    std::ofstream file(path, std::ios::binary);
    const auto write = [&file](const std::uint8_t* from, std::size_t count) {
        file.write(reinterpret_cast<const char*>(from), static_cast<std::streamsize>(count));
    };
    write(head.data(), head.size());
    const auto body_bytes = static_cast<std::size_t>(loop.end() - body);
    for (std::size_t left = bytes; left > 0;) {
        const std::size_t part = std::min(left, body_bytes);
        write(&*body, part);
        left -= part;
    }
    if (!file.flush()) {
        throw std::runtime_error("no room for " + path.string());
    }
}

// Tracks with such a file each, stretched, from the start of the Timeline on.
void add_long_sounds(engine::Project& project, const WorkFolder& folder, std::size_t count,
                     std::uint32_t seconds, const std::function<void(double)>& done)
{
    for (std::size_t t = 0; t < count; ++t) {
        const double bpm = 90.5 + static_cast<double>(t);
        const auto file = folder.path() / "long.wav";
        write_long_file(file, bpm, static_cast<unsigned>(t), seconds);
        const engine::TrackId track = project.add_audio_track("Long");
        project.set_track_volume(track, -24.0);
        (void)project.import_audio_clip(track, 0, file);
        std::filesystem::remove(file);
        const engine::ClipId clip = project.clip_at(track, 0);
        project.set_clip_stretch(clip, true);
        project.set_clip_stretch_mode(clip, engine::StretchMode::high_quality);
        project.set_clip_source_tempo(clip, engine::Tempo::from_bpm(bpm));
        (void)project.place_clip(track, project.as_on_timeline(clip), 0);
        done(static_cast<double>(t + 1) / static_cast<double>(count));
    }
}

engine::MediaServices from_disk(const WorkFolder& folder, const Options& options)
{
    return {.cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache"),
            .worker = std::make_shared<engine::BackgroundWorker>(),
            .from_disk = {.reader = std::make_shared<engine::DiskReader>(),
                          .longer_than = options.brief ? 1.0 : 60.0}};
}

// How much memory this program has, or nothing where that is not known.
std::optional<double> gigabytes_in_use()
{
#ifdef __linux__
    (void)malloc_trim(0); // what was freed is not in use
    std::ifstream file("/proc/self/statm");
    double all = 0.0;
    double resident = 0.0;
    if (file >> all >> resident) {
        return resident * static_cast<double>(sysconf(_SC_PAGESIZE)) / 1e9;
    }
#endif
    return std::nullopt;
}

} // namespace

Result from_the_disk(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    const engine::MediaServices services = from_disk(folder, options);
    engine::Project project(folder.path() / "project", engine::Project::default_scene_count,
                            services);
    const std::uint32_t seconds = options.brief ? 8 : 600;
    add_long_sounds(project, folder, options.brief ? 3 : 64, seconds,
                    [&](double done) { progress.update(0.4 * done); });
    wait_for(*services.worker);
    const std::string tracks =
        std::to_string(project.tracks().size()) + " tracks from the disk";
    Result all{.passed = true, .measured = {}};
    const auto play = [&](const std::string& how, double prepared,
                          const std::function<void(engine::Engine&, double)>& meanwhile) {
        // Not from the system's cache, which has the files just written.
        const bool fresh =
            forget_cached_files(folder.path() / "project") && forget_cached_files(folder.path() / "cache");
        const Result result =
            play_timeline_on_time(project, tracks + how, options, progress, prepared, meanwhile);
        all.passed = all.passed && result.passed;
        all.measured += (all.measured.empty() ? "" : "\n    ") + result.measured
                        + (fresh ? "" : "; perhaps from the system's cache");
    };
    play("", 0.4, {});

    const double every = options.brief ? 0.2 : 5.0;
    const int last_bar = options.brief ? 2 : 200;
    int located = 0;
    play(", with a locate every 5 s", 0.6, [&](engine::Engine& engine, double at) {
        if (at >= every * (located + 1)) {
            // Never where it has been.
            if (!engine.transport().locate((located * 67 % last_bar) * bar + bar / 16)) {
                throw std::runtime_error("the engine took no locate");
            }
            ++located;
        }
    });

    project.set_loop_range(options.brief
                               ? engine::LoopRange{.start = 0, .end = bar}
                               : engine::LoopRange{.start = 2 * bar, .end = 6 * bar});
    project.set_loops(true);
    play(" in a loop of 4 bars", 0.8, {});
    return all;
}

Result sound_in_memory(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    const std::size_t count = options.brief ? 3 : 40;
    const auto saved = folder.path() / "saved";
    {
        const engine::MediaServices services = from_disk(folder, options);
        engine::Engine engine;
        app::ProjectSession session(engine, folder.path() / "scratch", services);
        add_long_sounds(session.project(), folder, count, options.brief ? 8 : 600,
                        [&](double done) { progress.update(0.6 * done); });
        session.save_as(saved);
        wait_for(*services.worker);
    }
    const int rounds = options.brief ? 1 : 3;
    double most_seconds = 0.0; // beside reading
    double slowest = 0.0;
    double most_memory = 0.0;
    bool known = true;
    for (int round = 0; round < rounds; ++round) {
        (void)forget_cached_files(saved);
        const double reading = seconds_to_read(saved);
        const engine::MediaServices services = from_disk(folder, options);
        engine::Engine engine;
        engine::OfflineRenderer device(engine, {.sample_rate = 48000.0, .max_block_frames = 128});
        app::ProjectSession session(engine, folder.path() / "scratch", services);
        const std::optional<double> before = gigabytes_in_use();
        (void)forget_cached_files(saved);
        (void)forget_cached_files(folder.path() / "cache");
        const auto begin = Clock::now();
        session.open(saved);
        (void)device.render(128);
        const double took = seconds_since(begin);
        slowest = std::max(slowest, took);
        most_seconds = std::max(most_seconds, took - reading);
        wait_for(*services.worker);
        if (session.project().tracks().size() < count
            || !session.project().offline_media().empty()) {
            throw std::runtime_error("the Project did not open whole");
        }
        // It plays for a while, with the sound that this brings into memory.
        if (!engine.transport().play()) {
            throw std::runtime_error("the engine did not start the transport");
        }
        for (int second = 0; second < (options.brief ? 1 : 10); ++second) {
            const auto next = Clock::now() + std::chrono::seconds(1);
            (void)device.render(48'000);
            std::this_thread::sleep_until(next);
            const std::optional<double> now = gigabytes_in_use();
            known = before && now;
            most_memory = std::max(most_memory, known ? *now - *before : 0.0);
        }
        progress.update(0.6 + 0.4 * (round + 1) / rounds);
    }
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(2) << most_memory << " GB for " << count
             << " stereo tracks of 10 minutes, open and playing (target: under 1 GB)"
             << (known ? "" : ", which cannot be told on this system") << "; opened in "
             << slowest << " s, " << most_seconds
             << " s beside what its files take to read (target: under 3 s)";
    return {.passed = known && most_memory < 1.0 && most_seconds < 3.0,
            .measured = measured.str()};
}

Result found_transients(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    engine::Project project = project_in(folder);
    const auto file = folder.path() / "long.wav";
    write_long_file(file, 118.0, 7, options.brief ? 8 : 600);
    const engine::TimelineClip clip =
        project.read_audio_clip(file, false, engine::MediaStorage::reference);
    const std::shared_ptr<const engine::AudioData> audio = clip.clip.audio()->audio;
    std::size_t found = 0;
    double bpm = 0.0;
    const auto find = [&] {
        std::vector<engine::Transient> transients = engine::find_transients(*audio);
        std::erase_if(transients, [](const engine::Transient& transient) {
            return transient.strength_db < engine::weakest_transient_db(0.5);
        });
        const auto tempo =
            engine::find_tempo(transients, audio->frames(), audio->sample_rate());
        if (tempo) {
            (void)engine::follow_beats(transients, audio->frames(), audio->sample_rate(),
                                       tempo->bpm);
        }
        found = transients.size();
        bpm = tempo ? tempo->bpm : 0.0;
    };
    double slowest = 0.0;
    for (int round = 0; round < (options.brief ? 1 : 3); ++round) {
        const auto begin = Clock::now();
        find();
        slowest = std::max(slowest, seconds_since(begin));
    }
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << slowest << " s for " << found
             << " transients of 10 minutes in stereo, at " << bpm
             << " BPM (target: under 10 s); ";

    // Again and again, on the thread that does it in the app, while the tracks of PERF-1 play.
    const auto tracks = add_loops(project, folder, options.brief ? 4 : 64, progress);
    std::atomic<int> times{0};
    std::atomic<bool> busy{false};
    engine::BackgroundWorker worker;
    const Result played = play_on_time(
        project, std::to_string(tracks.size()) + " tracks beside it", options, progress, 0.2,
        [&](engine::Engine&, double) {
            if (!busy.exchange(true)) {
                worker.post([&] {
                    find();
                    ++times;
                    busy = false;
                });
            }
        });
    wait_for(worker);
    measured << played.measured << "; found " << times.load() << " times meanwhile";
    return {.passed = slowest < 10.0 && played.passed, .measured = measured.str()};
}

} // namespace evenflow::benchmark
