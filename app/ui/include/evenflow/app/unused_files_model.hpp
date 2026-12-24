// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_models.hpp>

#include <evenflow/engine/unused_media.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace evenflow::app {

// *Remove unused files...* (PRJ-51): the files in the Project's `media` folder that neither
// the Project nor its undo history, its takes, its documents on the disk or what was copied
// uses. Those that the user ticks go to the system's trash.
//
// UI thread only. The models must outlive it.
class UnusedFilesModel {
public:
    struct File {
        std::filesystem::path stored{};
        std::uintmax_t bytes = 0;
        bool ticked = false;
    };

    // `trash` moves a file to the system's trash; false if there is none for it.
    UnusedFilesModel(ProjectModels& models,
                     std::function<bool(const std::filesystem::path&)> trash);

    // Looks again. What was ticked stays so.
    void look();
    [[nodiscard]] const std::vector<File>& files() const noexcept { return files_; }
    void tick(std::size_t file, bool on);
    void tick_all(bool on);
    [[nodiscard]] std::size_t ticked() const;
    [[nodiscard]] std::uintmax_t ticked_bytes() const;

    // What is ticked goes to the trash. What there is no trash for stays, and asks_to_delete()
    // until the next look() or tick.
    void remove();
    [[nodiscard]] bool asks_to_delete() const noexcept { return asks_; }
    void delete_for_good();

    // What there is to say: what happened, or why nothing is offered.
    [[nodiscard]] const std::string& message() const noexcept { return message_; }

private:
    void take_away(const std::function<bool(const std::filesystem::path&)>& how, bool for_good);
    [[nodiscard]] engine::MediaInUse in_use() const;

    ProjectModels& models_;
    ProjectSession& session_;
    std::function<bool(const std::filesystem::path&)> trash_;
    std::filesystem::path folder_; // of the Project they are in
    std::vector<File> files_;
    bool asks_ = false;
    std::string message_;
};

// Such as "12.4 MB".
[[nodiscard]] std::string size_text(std::uintmax_t bytes);

} // namespace evenflow::app
