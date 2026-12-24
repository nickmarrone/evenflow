// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/timeline_layout.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

// How the user looks at a Project's Timeline.
struct TimelineLook {
    timeline_layout::Sight sight{};
    bool follow = true;   // keeps the position in sight while playing
    bool in_time = false; // the ruler counts minutes and seconds
    int taller = 0;       // the rows, than the layout has them
    // What edits snap to, of TimelineEditor::steps(); none goes by the zoom.
    std::optional<std::size_t> step{};
    std::map<std::uint64_t, int> own_taller{}; // for rows of their own height, by track
    // The lanes that are open, or were when their track's were folded away (LanesModel).
    struct Lane {
        std::string parameter; // LanesModel::text_of()
        int taller = 0;
        friend bool operator==(const Lane&, const Lane&) = default;
    };
    std::vector<Lane> lanes{};
    std::vector<std::uint64_t> unfolded{}; // the tracks whose lanes are in sight
    std::vector<std::uint64_t> takes{}; // the tracks whose takes are in sight (UI-147)
    int takes_taller = 0;               // their rows, all of them, than they start
    bool tempo = false; // the rows of tempo and time signature are
    [[nodiscard]] int taller_of(std::uint64_t track) const
    {
        const auto own = own_taller.find(track);
        return own != own_taller.end() ? own->second : taller;
    }
    friend bool operator==(const TimelineLook&, const TimelineLook&) = default;
};

// The looks of the Projects opened last, remembered on the computer by their folders and
// never in a Project (UI-125).
class TimelineViews {
public:
    static constexpr std::size_t most = 100;

    [[nodiscard]] TimelineLook of(const std::filesystem::path& project) const;
    // The Projects before the last hundred are forgotten.
    void keep(const std::filesystem::path& project, const TimelineLook& look);

    [[nodiscard]] std::string to_text() const;
    [[nodiscard]] static std::optional<TimelineViews> from_text(std::string_view text,
                                                                std::string* error = nullptr);
    // None if they cannot be read.
    [[nodiscard]] static TimelineViews load(const std::filesystem::path& settings_folder);
    bool save(const std::filesystem::path& settings_folder) const;

private:
    struct Kept {
        std::string project;
        TimelineLook look;
    };
    std::vector<Kept> kept_; // the last one last
};

} // namespace evenflow::app
