// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/audio_file_writer.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evenflow::app {

// What the user chose for the last export, kept in the settings folder (PRJ-44).
struct ExportChoices {
    enum class What : std::uint8_t { main, all_tracks, chosen_tracks };
    enum class Range : std::uint8_t { whole, loop, selection };

    What what = What::main;
    Range range = Range::whole;
    engine::AudioFileKind kind = engine::AudioFileKind::wav;
    int bits = 24;
    std::uint32_t sample_rate = 0; // 0: the device's
    bool dither = false;
    bool tail = true;
    int tail_seconds = 30; // at most
    bool as_loop = false;
    bool inside_groups = false;
    bool at_places = false; // files of their own for each stretch between places (TLN-16)
    // Where something comes from hardware (EXP-17). The tail is then this long (EXP-19).
    bool in_real_time = true;
    int live_tail_seconds = 5;
    std::filesystem::path folder{};

    static constexpr int max_tail_seconds = 600;
    friend bool operator==(const ExportChoices&, const ExportChoices&) = default;
};

[[nodiscard]] std::string to_text(const ExportChoices& choices);
// What the text has; what it does not say, or says wrongly, is as in new choices. Nullopt if it
// is no such text.
[[nodiscard]] std::optional<ExportChoices> export_choices_from_text(std::string_view text);

// The export window, without a window (UI-136): the choices, the files to come, what will be
// missing from them, and the export while it runs and once it has ended.
//
// While it runs, the engine rests, and nobody is to edit the Project: the window sees to that.
//
// UI thread only. The session and the engine must outlive it.
class ExportModel {
public:
    // `settings_file` is where the choices are kept; empty: nowhere.
    ExportModel(ProjectSession& session, engine::Engine& engine,
                std::filesystem::path settings_file = {});
    ~ExportModel();
    ExportModel(const ExportModel&) = delete;
    ExportModel& operator=(const ExportModel&) = delete;
    ExportModel(ExportModel&&) = delete;
    ExportModel& operator=(ExportModel&&) = delete;

    // What is selected now: the time, if any, and the tracks, which are the chosen ones until
    // choose() says otherwise. Forgets how the last export ended.
    struct Selected {
        std::optional<std::pair<engine::Tick, engine::Tick>> time{};
        std::vector<engine::TrackId> tracks{};
    };
    void begin(Selected selected);

    // ---- The choices ---------------------------------------------------------

    [[nodiscard]] const ExportChoices& choices() const noexcept { return choices_; }
    // FLAC has no floats: it then has 24 bits. Dither is on for 16 bits and off for others
    // when the bits change (EXP-7).
    void choose(ExportChoices choices);
    // The tracks there are to choose from, the way they are ordered, and which are chosen.
    struct TrackChoice {
        engine::TrackId id{};
        std::string name;
        bool chosen = false;
    };
    [[nodiscard]] std::vector<TrackChoice> tracks() const;
    void choose(engine::TrackId track, bool chosen);
    [[nodiscard]] std::uint32_t device_rate() const;
    // The tracks, and Main, whose sound comes from hardware: with none, or without a device, an
    // export in real time is not offered (EXP-17).
    [[nodiscard]] std::vector<std::string> from_hardware() const;
    [[nodiscard]] bool offers_real_time() const;
    // It is offered and chosen. The files then have the sample rate of the device.
    [[nodiscard]] bool in_real_time() const;
    [[nodiscard]] std::uint32_t sample_rate() const;

    // ---- What will come of them ----------------------------------------------

    struct File {
        std::string name; // with its extension
        std::optional<engine::TrackId> track{}; // none for Main
        std::size_t stretch = 0; // among stretches()
        std::uint64_t bytes = 0; // without the tail; for FLAC what it is at most
        bool replaces = false;
    };
    [[nodiscard]] std::vector<File> files() const;
    // From where to where; none if there is nothing to export.
    [[nodiscard]] std::optional<std::pair<engine::Tick, engine::Tick>> range() const;
    // What each file has: all of the range, or a part of it from place to place. What comes
    // before the first place is one too.
    struct Stretch {
        engine::Tick from = 0;
        engine::Tick to = 0;
        std::string name{}; // of the place it begins at; empty for all of the range
        friend bool operator==(const Stretch&, const Stretch&) = default;
    };
    [[nodiscard]] std::vector<Stretch> stretches() const;
    // Whether a place lies within the range, so that they can be divided.
    [[nodiscard]] bool offers_places() const;
    [[nodiscard]] double seconds() const; // of all the range, without the tail
    // What will be missing, a sentence each (EXP-15, EXP-16).
    [[nodiscard]] std::vector<std::string> warnings() const;
    // Why nothing can be exported now, in a sentence; empty if it can.
    [[nodiscard]] std::string refusal() const;

    // ---- The export ----------------------------------------------------------

    // Stops the transport and begins. Returns why it cannot; empty if it did. The caller has
    // asked about files that are replaced.
    std::string start();
    void cancel() noexcept;
    // To call regularly while running(). True once, when it has ended.
    bool poll();
    [[nodiscard]] bool running() const noexcept { return export_ != nullptr; }

    struct Progress {
        bool loading = false; // the plugins
        bool in_real_time = false;
        double done = 0.0;    // 0 to 1
        double speed = 0.0;   // how many times faster than it plays; 0 while not known
        double seconds_left = 0.0;
    };
    [[nodiscard]] Progress progress() const;

    // How the last one ended.
    struct Result {
        engine::TimelineExport::State state = engine::TimelineExport::State::done;
        std::string failure{};
        struct Written {
            std::string name;
            std::uint64_t bytes = 0;
            std::uint64_t clipped = 0;
            double over_db = 0.0; // how far above 0 dBFS it went
        };
        std::vector<Written> files{};
        std::filesystem::path folder{};
        // At which bars the sound was interrupted, a sentence each (EXP-20): it can be done again.
        std::vector<std::string> spoilt{};
    };
    [[nodiscard]] const std::optional<Result>& result() const noexcept { return result_; }
    void forget_result() noexcept { result_.reset(); }

private:
    // Lets the engine go on as before the export.
    void give_back();
    void begin_stretch();
    [[nodiscard]] double seconds_of(engine::Tick from, engine::Tick to) const;
    [[nodiscard]] std::vector<std::string>
    spoilt_bars(const std::vector<engine::TimelineExport::Spoilt>& spoilt) const;

    ProjectSession& session_;
    engine::Engine& engine_;
    std::filesystem::path settings_file_;
    ExportChoices choices_;
    Selected selected_;
    std::vector<File> writing_;
    std::vector<Stretch> parts_; // of the export that runs, and which it is at
    std::size_t part_ = 0;
    double before_ = 0.0; // seconds of those that are done
    std::vector<engine::TimelineExport::Spoilt> spoilt_;
    std::vector<Result::Written> written_;
    double length_ = 0.0; // of what is written, in seconds
    std::chrono::steady_clock::time_point began_{};
    bool live_ = false;           // the export that runs is in real time
    engine::Tick stood_at_ = 0;   // the transport, before that
    std::unique_ptr<engine::TimelineExport> export_;
    std::optional<Result> result_;
};

} // namespace evenflow::app
