// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/media_search.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace evenflow::app {

// What a background search for missing media looks for and in (AUD-50).
struct MediaSearchSetup {
    std::vector<std::filesystem::path> folders;
    // The files that are missing, as the clips name them; only each one's name
    // is searched for.
    std::vector<std::filesystem::path> wanted;
    engine::MediaSearchLimits limits;
};

struct MediaSearchOutcome {
    // The files asked for, as the setup had them, and what was found for each.
    std::vector<std::filesystem::path> wanted;
    engine::MediaSearchResult result;
    // Empty, or why the search failed altogether.
    std::string error;
};

// Runs one search for missing media on a thread of its own, so the window
// never waits for it (AUD-50), as PluginScanService does a scan: the thread
// touches nothing but its own state, and hands the outcome over to be taken by
// the UI thread with take_result(), so no callback runs on the wrong thread or
// after the service is gone.
//
// Destroying the service, or cancel(), stops the search promptly; the
// destructor waits for the thread, which is then quick.
//
// UI thread only.
class MediaSearchService {
public:
    MediaSearchService();
    ~MediaSearchService();

    MediaSearchService(const MediaSearchService&) = delete;
    MediaSearchService& operator=(const MediaSearchService&) = delete;
    MediaSearchService(MediaSearchService&&) = delete;
    MediaSearchService& operator=(MediaSearchService&&) = delete;

    // Begins a search and returns at once. Does nothing while a search runs or
    // its outcome is waiting to be taken.
    void start(MediaSearchSetup setup);
    // Asks a running search to stop and returns at once.
    void cancel() noexcept;
    // Whether a search runs, or has finished and its outcome is not taken yet.
    [[nodiscard]] bool busy() const noexcept;
    // The outcome of a finished search, once.
    [[nodiscard]] std::optional<MediaSearchOutcome> take_result();

private:
    struct State;

    void join();

    std::shared_ptr<State> state_;
    std::thread thread_; // last: starts when everything above exists
};

} // namespace evenflow::app
