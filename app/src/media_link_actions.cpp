// SPDX-License-Identifier: AGPL-3.0-or-later

#include "media_link_actions.hpp"
#include "juce_text.hpp"

#include <evenflow/app/clip_model.hpp>

#include <cstddef>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 5;
// More than this many missing files go under one item.
constexpr std::size_t most_files_listed = 8;

std::string name_of(const std::filesystem::path& file)
{
    return engine::utf8(file.filename());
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

// A menu can outlive this object (the Project is replaced under it): an item then does
// nothing.
std::function<void()> MediaLinkActions::when_here(std::function<void()> action) const
{
    return [alive = std::weak_ptr<bool>(alive_), action = std::move(action)] {
        if (const auto still = alive.lock(); still && *still) {
            action();
        }
    };
}

void MediaLinkActions::add_candidates(juce::PopupMenu& menu, const MediaRelinkModel::Choice& choice)
{
    for (const std::filesystem::path& file : choice.candidates) {
        // By path, not by place in the list: the list can change while the menu is open.
        menu.addItem(juce::String(engine::utf8(file)),
                     when_here([this, missing_file = choice.missing, file] {
                         say_(model_.link(missing_file, file));
                         changed_();
                     }));
    }
}

void MediaLinkActions::link(const std::filesystem::path& missing, juce::Component& from)
{
    for (const auto& choice : model_.choices()) {
        if (choice.missing == missing) {
            juce::PopupMenu menu;
            add_candidates(menu, choice);
            menu.addSeparator();
            menu.addItem("Another file...", when_here([this, missing] { choose_file(missing); }));
            menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&from));
            return;
        }
    }
    choose_file(missing);
}

bool MediaLinkActions::searching() const { return model_.searching(); }
void MediaLinkActions::stop_searching() { model_.cancel_search(); }

void MediaLinkActions::add_menu_items(juce::PopupMenu& menu)
{
    const auto missing = model_.missing();
    if (missing.empty() && model_.choices().empty() && !model_.searching()) {
        return;
    }
    menu.addSeparator();
    for (std::size_t n = 0; n < missing.size() && n < most_files_listed; ++n) {
        const std::filesystem::path file = missing[n].file;
        menu.addItem(juce::String("Link \"" + name_of(file) + "\"..."),
                     when_here([this, file] { choose_file(file); }));
    }
    if (model_.searching()) {
        menu.addItem("Stop searching for missing media", when_here([this] { model_.cancel_search(); }));
    } else if (!missing.empty()) {
        menu.addItem("Search a folder for missing media...", when_here([this] { search_folder(); }));
    }
    for (std::size_t n = 0; n < model_.choices().size(); ++n) {
        const auto& choice = model_.choices()[n];
        juce::PopupMenu candidates;
        add_candidates(candidates, choice);
        menu.addSubMenu(juce::String("Choose a file for \"" + name_of(choice.missing) + "\" ("
                                + std::to_string(choice.candidates.size())
                                + (choice.candidates.size() == 1 ? " match)" : " matches)")),
                        candidates);
    }
}

void MediaLinkActions::choose_file(const std::filesystem::path& missing)
{
    chooser_ = std::make_unique<juce::FileChooser>(
        juce::String("Choose the file for \"" + name_of(missing) + "\""), juce::File(),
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
                say_("Searching " + engine::utf8(path_of(folder)) + " for the missing files...");
            }
        });
}

} // namespace evenflow::app
