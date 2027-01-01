// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-25: the first list of 100 000 files is made in under 2 minutes from a local disk, while a
// song plays without dropouts; after that the browser opens within 200 ms.

#include "benchmark.hpp"
#include "disk_files.hpp"
#include "paced_playback.hpp"
#include "projects.hpp"

#include <evenflow/app/browser_library.hpp>
#include <evenflow/app/browser_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/project_models.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/sound_index.hpp>
#include <evenflow/engine/engine.hpp>

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>

namespace evenflow::benchmark {

namespace {

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point begin)
{
    return std::chrono::duration<double>(Clock::now() - begin).count();
}

// Short sounds, each another, a thousand in a folder.
void write_sounds(const std::filesystem::path& folder, std::size_t count, JobProgress& progress)
{
    for (std::size_t n = 0; n < count; ++n) {
        const auto inside = folder / ("Pack " + std::to_string(n / 1000));
        if (n % 1000 == 0) {
            std::filesystem::create_directories(inside);
            progress.update(0.3 * static_cast<double>(n) / static_cast<double>(count));
        }
        test::Bytes data;
        for (std::size_t sample = 0; sample < 1000; ++sample) {
            test::append_i16(data, static_cast<std::int16_t>((n * 7 + sample * (n % 97 + 1)) % 20000));
        }
        test::write_file(inside / ("Sound " + std::to_string(n) + ".wav"),
                         test::wav_file({.channels = 1, .sample_rate = 48000}, data));
    }
}

bool ready(const app::BrowserLibrary& library)
{
    return std::ranges::all_of(library.sounds().folders(), [](const app::SoundIndex::Folder& folder) {
        return folder.state == app::SoundIndex::State::ready;
    });
}

} // namespace

Result browser_list(const Options& options, JobProgress& progress)
{
    const std::size_t count = options.brief ? 50 : 100'000;
    const WorkFolder folder(options.folder);
    const auto sounds = folder.path() / "Sounds";
    write_sounds(sounds, count, progress);
    engine::Project project = project_in(folder);
    (void)add_grouped_loops(project, folder, options, progress, 32);
    const bool from_disk = forget_cached_files(sounds);

    // The list is made while the song plays.
    auto library = std::make_unique<app::BrowserLibrary>(folder.path() / "settings");
    std::optional<Clock::time_point> began;
    std::optional<double> made;
    const auto look = [&] {
        if (!began) {
            began = Clock::now();
            if (const std::string no = library->add_folder(sounds); !no.empty()) {
                throw std::runtime_error("the folder is not listed: " + no);
            }
        }
        (void)library->poll();
        if (!made && ready(*library)) {
            made = seconds_since(*began);
        }
    };
    Pace pace;
    pace.seconds = options.brief ? 30.0 : 150.0;
    pace.done = [&](double at) { return made && at > (options.brief ? 0.5 : 20.0); };
    const Result played = play_on_time(
        project, "half of the tracks of PERF-4 while the browser lists sounds", options, progress,
        0.4, [&](engine::Engine&, double) { look(); }, pace);
    if (!made) {
        return {.passed = false, .measured = "the list was not done in time; " + played.measured};
    }
    const std::size_t listed = library->sounds().folders().front().files->size();
    if (listed != count) {
        throw std::runtime_error("the browser lists " + std::to_string(listed) + " sounds");
    }

    // At the next start: the first look at it, and the one that the user takes after that.
    library.reset();
    engine::Engine engine;
    app::ProjectSession session(engine, folder.path() / "Untitled");
    const app::PluginCatalog catalog;
    app::ProjectModels models(session, engine, catalog, folder.path() / "settings");
    (void)models.open();
    library = std::make_unique<app::BrowserLibrary>(folder.path() / "settings");
    const auto start = Clock::now();
    while (library->sounds().folders().front().files->size() < count) {
        if (seconds_since(start) > 60.0) {
            throw std::runtime_error("the kept list does not come back");
        }
        (void)library->poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    double slowest_ms = 0.0;
    for (int n = 0; n < 5; ++n) {
        // As the panel does when it is opened.
        const auto begin = Clock::now();
        app::BrowserModel browser(*library, models);
        browser.show(app::BrowserModel::Section::sounds);
        browser.look_again();
        (void)browser.refresh();
        if (browser.size() != count) {
            throw std::runtime_error("the browser shows " + std::to_string(browser.size()) + " sounds");
        }
        slowest_ms = std::max(slowest_ms, 1000.0 * seconds_since(begin));
    }

    std::ostringstream measured;
    measured << std::fixed << std::setprecision(1) << count << " files are listed in " << *made
             << " s (target: under 120), " << (from_disk ? "read from the disk" : "from the system's cache")
             << ", and then the browser has them in " << slowest_ms << " ms (target: under 200); "
             << played.measured;
    return {.passed = played.passed && *made < 120.0 && slowest_ms < 200.0,
            .measured = measured.str()};
}

} // namespace evenflow::benchmark
