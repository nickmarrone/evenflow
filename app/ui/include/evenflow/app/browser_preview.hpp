// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/sound_preview.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace evenflow::app {

// Plays what is chosen in the browser (BRW-8): reads it, and stretches it to the Project's
// tempo, on a thread of its own, and hands it to the engine. Of sounds chosen one after the
// other only the last is made ready.
//
// UI thread only.
class BrowserPreview {
public:
    // The sound's first minute is heard, and no more.
    static constexpr double longest_seconds = 60.0;

    struct Settings {
        bool on = true;
        bool in_time = false;
        double volume = engine::SoundPreview::default_volume;
        friend bool operator==(const Settings&, const Settings&) = default;
    };

    // The settings are kept in the browser's part of that folder, for the next start.
    BrowserPreview(engine::Engine& engine, const std::filesystem::path& settings_folder);
    ~BrowserPreview();
    BrowserPreview(const BrowserPreview&) = delete;
    BrowserPreview& operator=(const BrowserPreview&) = delete;

    [[nodiscard]] const Settings& settings() const noexcept { return settings_; }
    // Returns why they could not be kept, or nothing. Switched off it is silent.
    std::string set(const Settings& settings);

    // Plays the file in place of any other, if it is on, for a Project with this time.
    void play(const std::filesystem::path& file, const engine::PreviewTime& time);
    void stop();
    // Call regularly: hands over what is ready. Why a sound could not be read, or nothing.
    std::string poll();
    // Whether one is made ready, waits or sounds.
    [[nodiscard]] bool busy() const;

private:
    // What the thread and this share, which can outlive this.
    struct Shared {
        std::atomic<std::uint64_t> wanted{0}; // the number of the last one chosen
        std::mutex mutex;
        std::shared_ptr<const engine::AudioData> ready;
        bool on_beat = false;
        std::string problem;
        std::uint64_t done = 0; // the number of the last one made ready, or not
    };

    engine::Engine& engine_;
    std::filesystem::path file_;
    Settings settings_;
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
    engine::BackgroundWorker worker_;
};

} // namespace evenflow::app
