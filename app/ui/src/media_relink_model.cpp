// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/media_relink_model.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace evenflow::app {

namespace {

std::string name_of(const std::filesystem::path& file)
{
    const std::u8string text = file.filename().u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::string files(std::size_t count)
{
    return std::to_string(count) + (count == 1 ? " file" : " files");
}

} // namespace

MediaRelinkModel::MediaRelinkModel(ProjectSession& session)
    : session_(session), listed_(session.generation())
{
}

std::vector<engine::OfflineMedia> MediaRelinkModel::missing() const
{
    return session_.project().offline_media();
}

std::string MediaRelinkModel::link(const std::filesystem::path& missing,
                                   const std::filesystem::path& file)
{
    std::size_t relinked = 0;
    std::string message = session_.grid().relink_media({{.missing = missing, .file = file}},
                                                       &relinked);
    if (relinked > 0) {
        std::erase_if(choices_, [&](const Choice& choice) { return choice.missing == missing; });
        std::erase(not_found_, missing);
    }
    return message;
}

bool MediaRelinkModel::search(std::vector<std::filesystem::path> folders)
{
    if (folders.empty() || service_.busy()) {
        return false;
    }
    MediaSearchSetup setup;
    for (const engine::OfflineMedia& media : session_.project().offline_media()) {
        setup.wanted.push_back(media.file);
    }
    if (setup.wanted.empty()) {
        return false;
    }
    setup.folders = std::move(folders);
    searched_ = session_.generation();
    service_.start(std::move(setup));
    return true;
}

void MediaRelinkModel::cancel_search() noexcept
{
    service_.cancel();
}

bool MediaRelinkModel::poll()
{
    // The lists belong to the Project they were found for.
    bool changed = false;
    if (listed_ != session_.generation()) {
        listed_ = session_.generation();
        changed = !choices_.empty() || !not_found_.empty() || !report_.empty();
        choices_.clear();
        not_found_.clear();
        report_.clear();
    }
    // A choice for a file that is no longer offline (linked another way, or
    // its clips deleted) is none.
    if (!choices_.empty()) {
        const std::vector<engine::OfflineMedia> offline = session_.project().offline_media();
        const auto dropped = std::erase_if(choices_, [&](const Choice& choice) {
            return std::ranges::none_of(offline, [&](const engine::OfflineMedia& media) {
                return media.file == choice.missing;
            });
        });
        changed = changed || dropped > 0;
    }
    auto outcome = service_.take_result();
    if (!outcome) {
        return changed;
    }
    if (searched_ != session_.generation()) {
        return changed; // for a Project that is gone
    }
    choices_.clear();
    not_found_.clear();
    if (!outcome->error.empty()) {
        report_ = outcome->error;
        return true;
    }

    // Only what is still offline can be linked.
    const std::vector<engine::OfflineMedia> offline = session_.project().offline_media();
    std::vector<GridModel::MediaLink> links;
    // A search that did not go everywhere cannot know that a match is the only
    // one, so it links nothing by itself.
    const bool complete = !outcome->result.cancelled && !outcome->result.truncated;
    for (std::size_t n = 0; n < outcome->wanted.size() && n < outcome->result.matches.size(); ++n) {
        const std::filesystem::path& wanted = outcome->wanted[n];
        const auto& matches = outcome->result.matches[n];
        const bool still = std::ranges::any_of(
            offline, [&](const engine::OfflineMedia& media) { return media.file == wanted; });
        if (!still) {
            continue;
        }
        // Two missing files of one name (the "kick.wav" of two kits) have the
        // same matches: which is whose is for the user to say.
        const bool only_one_so_named =
            std::ranges::count_if(outcome->wanted, [&](const std::filesystem::path& other) {
                return engine::same_media_name(other, wanted);
            }) == 1;
        if (matches.size() == 1 && complete && only_one_so_named) {
            links.push_back({.missing = wanted, .file = matches.front()});
        } else if (!matches.empty()) {
            choices_.push_back({.missing = wanted, .candidates = matches});
        } else {
            not_found_.push_back(wanted);
        }
    }

    std::string refused;
    if (!links.empty()) {
        refused = session_.grid().relink_media(links);
    }
    // A file that was refused is still offline; list it so the user sees it.
    const std::vector<engine::OfflineMedia> after = session_.project().offline_media();
    std::size_t linked_files = 0;
    for (const GridModel::MediaLink& one : links) {
        const bool gone = std::ranges::none_of(
            after, [&](const engine::OfflineMedia& media) { return media.file == one.missing; });
        linked_files += gone ? 1 : 0;
    }

    report_.clear();
    if (outcome->result.cancelled) {
        report_ = "The search was stopped. ";
    }
    report_ += "Linked " + files(linked_files);
    if (!choices_.empty()) {
        report_ += "; " + files(choices_.size())
                   + (choices_.size() == 1 ? " needs a choice" : " need a choice");
    }
    if (!not_found_.empty()) {
        report_ += "; not found:";
        for (const std::filesystem::path& file : not_found_) {
            report_ += " \"" + name_of(file) + "\"";
        }
    }
    report_ += ".";
    if (outcome->result.truncated) {
        report_ += " The search stopped at its limits, so there may be more.";
    }
    if (!refused.empty()) {
        report_ += "\n" + refused;
    }
    return true;
}

std::string MediaRelinkModel::choose(std::size_t index, std::size_t candidate)
{
    if (index >= choices_.size() || candidate >= choices_[index].candidates.size()) {
        return "That choice is no longer there.";
    }
    const std::filesystem::path missing = choices_[index].missing;
    const std::filesystem::path file = choices_[index].candidates[candidate];
    return link(missing, file);
}

void MediaRelinkModel::leave(std::size_t index)
{
    if (index < choices_.size()) {
        choices_.erase(choices_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

} // namespace evenflow::app
