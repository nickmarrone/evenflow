// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/unused_files_model.hpp>

#include <algorithm>
#include <cstdio>
#include <set>
#include <utility>

namespace evenflow::app {

std::string size_text(std::uintmax_t bytes)
{
    char text[32];
    const auto amount = static_cast<double>(bytes);
    if (bytes >= 1'000'000'000) {
        (void)std::snprintf(text, sizeof text, "%.1f GB", amount / 1e9);
    } else if (bytes >= 100'000) {
        (void)std::snprintf(text, sizeof text, "%.1f MB", amount / 1e6);
    } else {
        (void)std::snprintf(text, sizeof text, "%.0f kB", std::max(amount / 1e3, 1.0));
    }
    return text;
}

UnusedFilesModel::UnusedFilesModel(ProjectModels& models,
                                   std::function<bool(const std::filesystem::path&)> trash)
    : models_(models), session_(models.session), trash_(std::move(trash))
{
}

engine::MediaInUse UnusedFilesModel::in_use() const
{
    engine::MediaInUse used(session_.project().folder());
    used.add(session_.project());
    session_.history().for_each_document(
        [&used](const engine::ProjectSnapshot& document) { used.add(document); });
    for (const engine::ListedRecording& found : session_.recordings_to_settle()) {
        used.add(found.file);
    }
    if (const OpenProjectModels* const open = models_.opened()) {
        open->clipboard.for_each_media_file(
            [&used](const std::filesystem::path& file) { used.add(file); });
    }
    used.add_documents();
    return used;
}

void UnusedFilesModel::look()
{
    std::set<std::filesystem::path> ticked;
    const bool same = std::exchange(folder_, session_.project().folder()) == folder_;
    for (const File& file : files_) {
        if (file.ticked && same) {
            ticked.insert(file.stored);
        }
    }
    files_.clear();
    asks_ = false;
    message_.clear();
    if (session_.records()) {
        message_ = "Files are being recorded. Look again once that has ended.";
        return;
    }
    if (const OpenProjectModels* const open = models_.opened();
        open != nullptr && open->consolidator.running()) {
        message_ = "Clips are being consolidated. Look again once that has ended.";
        return;
    }
    if (const OpenProjectModels* const open = models_.opened();
        open != nullptr && open->freezing.busy()) {
        message_ = "Tracks are being frozen or bounced. Look again once that has ended.";
        return;
    }
    try {
        for (engine::UnusedMedia& file : in_use().unused()) {
            const bool was = ticked.contains(file.stored);
            files_.push_back(
                {.stored = std::move(file.stored), .bytes = file.bytes, .ticked = was});
        }
        if (files_.empty()) {
            message_ = "Everything in the Project's media folder is used.";
        }
    } catch (const std::exception& problem) {
        files_.clear();
        message_ = problem.what();
    }
}

void UnusedFilesModel::tick(std::size_t file, bool on)
{
    files_.at(file).ticked = on;
    asks_ = false;
}

void UnusedFilesModel::tick_all(bool on)
{
    for (File& file : files_) {
        file.ticked = on;
    }
    asks_ = false;
}

std::size_t UnusedFilesModel::ticked() const
{
    return static_cast<std::size_t>(std::ranges::count_if(files_, &File::ticked));
}

std::uintmax_t UnusedFilesModel::ticked_bytes() const
{
    std::uintmax_t bytes = 0;
    for (const File& file : files_) {
        bytes += file.ticked ? file.bytes : 0;
    }
    return bytes;
}

void UnusedFilesModel::remove()
{
    take_away(trash_, false);
}

void UnusedFilesModel::delete_for_good()
{
    if (asks_) {
        take_away(
            [](const std::filesystem::path& file) {
                std::error_code trouble;
                return std::filesystem::remove(file, trouble) && !trouble;
            },
            true);
    }
}

void UnusedFilesModel::take_away(const std::function<bool(const std::filesystem::path&)>& how,
                                 bool for_good)
{
    if (session_.editor().holds_back()) {
        return;
    }
    look(); // an edit may use one of them by now
    std::size_t gone = 0;
    std::uintmax_t bytes = 0;
    std::size_t left = 0;
    for (const File& file : files_) {
        if (file.ticked && how(session_.project().folder() / file.stored)) {
            ++gone;
            bytes += file.bytes;
        } else if (file.ticked) {
            ++left;
        }
    }
    if (gone + left == 0) {
        return; // look() says why, if there is a reason
    }
    look();
    const auto files = [](std::size_t many) {
        return std::to_string(many) + (many == 1 ? " file" : " files");
    };
    std::string said;
    if (gone > 0) {
        said = files(gone) + ", " + size_text(bytes)
               + (for_good ? ", deleted." : ", moved to the trash.");
    }
    if (left > 0) {
        said += (said.empty() ? "" : " ") + files(left)
                + (for_good ? " could not be deleted."
                            : " cannot go to the trash. Deleted for good, there is no way back.");
        asks_ = !for_good;
    }
    message_ = std::move(said);
}

} // namespace evenflow::app
