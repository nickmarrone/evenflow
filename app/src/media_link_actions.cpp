// SPDX-License-Identifier: AGPL-3.0-or-later

#include "media_link_actions.hpp"

#include <evenflow/app/clip_model.hpp>

#include <cstddef>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 5;
// More than this many missing files go under one item.
constexpr std::size_t most_files_listed = 8;

juce::String text_of(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
}

std::string utf8_of(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::filesystem::path path_of(const juce::File& file)
{
    const juce::String text = file.getFullPathName();
    return std::filesystem::path(reinterpret_cast<const char8_t*>(text.toRawUTF8()));
}

std::string name_of(const std::filesystem::path& file)
{
    return utf8_of(file.filename());
}

} // namespace

MediaLinkActions::MediaLinkActions(MediaRelinkModel& model,
                                   std::function<void(const std::string&)> say,
                                   std::function<void()> changed)
    : model_(model), say_(std::move(say)), changed_(std::move(changed))
{
    startTimerHz(refreshes_per_second);
}

MediaLinkActions::~MediaLinkActions()
{
    stopTimer();
    *alive_ = false;
    model_.cancel_search();
}

void MediaLinkActions::timerCallback()
{
    if (model_.poll()) {
        say_(model_.report());
        changed_();
    }
}

void MediaLinkActions::add_menu_items(juce::PopupMenu& menu)
{
    const auto missing = model_.missing();
    if (missing.empty() && model_.choices().empty() && !model_.searching()) {
        return;
    }
    menu.addSeparator();
    // A menu can outlive this object (the Project is replaced under it): an
    // item then does nothing.
    const auto act = [alive = std::weak_ptr<bool>(alive_)](std::function<void()> action) {
        return [alive, action = std::move(action)] {
            if (const auto still = alive.lock(); still && *still) {
                action();
            }
        };
    };
    for (std::size_t n = 0; n < missing.size() && n < most_files_listed; ++n) {
        const std::filesystem::path file = missing[n].file;
        menu.addItem(text_of("Link \"" + name_of(file) + "\"..."),
                     act([this, file] { choose_file(file); }));
    }
    if (model_.searching()) {
        menu.addItem("Stop searching for missing media", act([this] { model_.cancel_search(); }));
    } else if (!missing.empty()) {
        menu.addItem("Search a folder for missing media...", act([this] { search_folder(); }));
    }
    for (std::size_t n = 0; n < model_.choices().size(); ++n) {
        const auto& choice = model_.choices()[n];
        juce::PopupMenu candidates;
        for (std::size_t c = 0; c < choice.candidates.size(); ++c) {
            // By path, not by place in the list: the list can change while the
            // menu is open.
            candidates.addItem(text_of(utf8_of(choice.candidates[c])),
                               act([this, missing_file = choice.missing, file = choice.candidates[c]] {
                                   say_(model_.link(missing_file, file));
                                   changed_();
                               }));
        }
        menu.addSubMenu(text_of("Choose a file for \"" + name_of(choice.missing) + "\" ("
                                + std::to_string(choice.candidates.size())
                                + (choice.candidates.size() == 1 ? " match)" : " matches)")),
                        candidates);
    }
}

void MediaLinkActions::choose_file(const std::filesystem::path& missing)
{
    chooser_ = std::make_unique<juce::FileChooser>(
        text_of("Choose the file for \"" + name_of(missing) + "\""), juce::File(),
        juce::String(audio_file_patterns()));
    chooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this, alive = std::weak_ptr<bool>(alive_), missing](const juce::FileChooser& chooser) {
            const auto still = alive.lock();
            const juce::File file = chooser.getResult();
            if (!still || !*still || file == juce::File()) {
                return;
            }
            say_(model_.link(missing, path_of(file)));
            changed_();
        });
}

void MediaLinkActions::search_folder()
{
    chooser_ = std::make_unique<juce::FileChooser>("Choose a folder to search for the missing files",
                                                   juce::File());
    chooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [this, alive = std::weak_ptr<bool>(alive_)](const juce::FileChooser& chooser) {
            const auto still = alive.lock();
            const juce::File folder = chooser.getResult();
            if (!still || !*still || folder == juce::File()) {
                return;
            }
            if (model_.search({path_of(folder)})) {
                say_("Searching " + utf8_of(path_of(folder)) + " for the missing files...");
            }
        });
}

} // namespace evenflow::app
