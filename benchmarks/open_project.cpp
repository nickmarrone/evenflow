// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-3: a Project with 64 tracks opens in under 3 seconds. Opening is what
// the app's File > Open does short of drawing: it reads the document and the
// media, and hands the engine, which is running, a Project ready to play. PERF-13: one with 2000
// clips on the Timeline and 100 000 points in under 3 seconds more than its files take to read.

#include "benchmark.hpp"
#include "projects.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <future>
#include <iomanip>
#include <memory>
#include <sstream>
#include <vector>

#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

namespace evenflow::benchmark {

namespace {

using Clock = std::chrono::steady_clock;

// Makes the next read of every file in `folder` come from the disk, as it does
// after the computer starts. Returns false where the system has no way to.
bool forget_cached_files([[maybe_unused]] const std::filesystem::path& folder)
{
#ifdef __linux__
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const int file = ::open(entry.path().c_str(), O_RDONLY | O_CLOEXEC);
        if (file < 0) {
            return false;
        }
        const bool forgotten =
            ::fsync(file) == 0 && ::posix_fadvise(file, 0, 0, POSIX_FADV_DONTNEED) == 0;
        ::close(file);
        if (!forgotten) {
            return false;
        }
    }
    return true;
#else
    return false;
#endif
}

// Waits until `worker` has done everything asked of it so far.
void wait_for(engine::BackgroundWorker& worker)
{
    std::promise<void> done;
    worker.post([&done] { done.set_value(); });
    done.get_future().wait();
}

// How long the files in `folder` take to read, one after another.
double seconds_to_read(const std::filesystem::path& folder)
{
    std::vector<char> into(1U << 20U);
    const auto begin = Clock::now();
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) {
        if (entry.is_regular_file() && entry.path().extension() == ".wav") {
            std::ifstream file(entry.path(), std::ios::binary);
            while (file.read(into.data(), static_cast<std::streamsize>(into.size()))) {
            }
        }
    }
    return std::chrono::duration<double>(Clock::now() - begin).count();
}

} // namespace

Result open_project(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    const std::size_t track_count = options.brief ? 4 : 64;
    const std::size_t clips_per_track = options.brief ? 1 : 4;
    const engine::MediaServices services{
        .cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache"),
        .worker = std::make_shared<engine::BackgroundWorker>()};
    const auto saved = folder.path() / "saved";
    {
        engine::Engine engine;
        app::ProjectSession session(engine, folder.path() / "scratch", services);
        engine::Project& project = session.project();
        const engine::ModulatorId lfo = project.add_lfo();
        for (std::size_t t = 0; t < track_count; ++t) {
            const engine::TrackId track =
                t == 0 ? project.tracks().front().id : project.add_audio_track("Loop");
            (void)project.add_offset(lfo, engine::TrackVolumeDestination{track}, 0.1);
            for (std::size_t scene = 0; scene < clips_per_track; ++scene) {
                // Loops of 4 bars, every file different, half at 44.1 kHz.
                const auto variant = static_cast<unsigned>(t * clips_per_track + scene);
                const auto file = folder.path() / "loop.wav";
                test::write_file(file, loop_file(variant % 2 == 0 ? 48000 : 44100,
                                                 90.5 + static_cast<double>(t), 16, variant));
                (void)project.import_audio_clip(track, scene, file, true);
            }
            progress.update(0.8 * static_cast<double>(t) / static_cast<double>(track_count));
        }
        session.save_as(saved);
        wait_for(*services.worker);
    }

    const int rounds = options.brief ? 1 : 5;
    double slowest = 0.0;
    bool from_disk = true;
    for (int round = 0; round < rounds; ++round) {
        engine::Engine engine;
        engine::OfflineRenderer device(engine, {.sample_rate = 48000.0, .max_block_frames = 128});
        app::ProjectSession session(engine, folder.path() / "scratch", services);
        from_disk = forget_cached_files(saved) && forget_cached_files(folder.path() / "cache");
        const auto begin = Clock::now();
        session.open(saved);
        (void)device.render(128);
        slowest = std::max(slowest, std::chrono::duration<double>(Clock::now() - begin).count());
        wait_for(*services.worker);
        if (session.project().tracks().size() != track_count
            || !session.project().offline_media().empty()) {
            throw std::runtime_error("the Project did not open whole");
        }
        progress.update(0.8 + 0.2 * (round + 1) / rounds);
    }

    std::ostringstream measured;
    measured << std::fixed << std::setprecision(2) << slowest << " s for " << track_count
             << " tracks with " << track_count * clips_per_track << " files, the slowest of "
             << rounds << (from_disk ? ", read from the disk" : ", read from the system's cache")
             << " (target: under 3 s)";
    return {.passed = slowest < 3.0, .measured = measured.str()};
}

Result open_timeline(const Options& options, JobProgress& progress)
{
    const WorkFolder folder(options.folder);
    const engine::MediaServices services{
        .cache = std::make_shared<engine::DecodeCache>(folder.path() / "cache"),
        .worker = std::make_shared<engine::BackgroundWorker>()};
    const auto saved = folder.path() / "saved";
    Song song;
    {
        engine::Engine engine;
        app::ProjectSession session(engine, folder.path() / "scratch", services);
        song = add_song(session.project(), folder, options.brief ? 1000 : 100'000, options,
                        progress);
        session.save_as(saved);
        wait_for(*services.worker);
    }
    const int rounds = options.brief ? 1 : 5;
    double most = 0.0;
    double reading = 0.0;
    for (int round = 0; round < rounds; ++round) {
        (void)forget_cached_files(saved);
        const double read = seconds_to_read(saved);
        engine::Engine engine;
        engine::OfflineRenderer device(engine, {.sample_rate = 48000.0, .max_block_frames = 128});
        app::ProjectSession session(engine, folder.path() / "scratch", services);
        (void)forget_cached_files(saved);
        (void)forget_cached_files(folder.path() / "cache");
        const auto begin = Clock::now();
        session.open(saved);
        (void)device.render(128);
        const double took = std::chrono::duration<double>(Clock::now() - begin).count();
        wait_for(*services.worker);
        std::size_t clips = 0;
        for (const engine::Track& track : session.project().tracks()) {
            clips += track.timeline.size();
        }
        if (clips != song.clips.size()) {
            throw std::runtime_error("the Project did not open whole");
        }
        if (took - read > most || round == 0) {
            most = took - read;
            reading = read;
        }
        progress.update(0.3 + 0.7 * (round + 1) / rounds);
    }
    std::ostringstream measured;
    measured << std::fixed << std::setprecision(2) << most << " s beside the " << reading
             << " s that its files take to read, for " << song.tracks.size() << " tracks with "
             << song.clips.size() << " clips and " << song.points
             << " points, the slowest of " << rounds << " (target: under 3 s)";
    return {.passed = most < 3.0, .measured = measured.str()};
}

} // namespace evenflow::benchmark
