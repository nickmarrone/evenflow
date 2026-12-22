// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/media_relink_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace evenflow::app {

// What the user can do about missing media (AUD-50, UI-22), as menu items and
// file choosers: pick the file for one missing file, search a folder for them
// all, pick among several matches. Every view that shows a missing file offers
// the same actions through this one object, so they behave alike. Nothing here
// is a dialog that waits: choosers are asynchronous, and what happened is told
// through `say`, which the window shows in the status bar (never a modal dialog,
// UI-22).
//
// It polls the model on a timer, so the outcome of a search is taken as it
// arrives. The model must outlive it.
class MediaLinkActions final : private juce::Timer {
public:
    // `say` shows a message to the user; `changed` is called after the
    // Project's media changed, for the views to repaint.
    MediaLinkActions(MediaRelinkModel& model, std::function<void(const std::string&)> say,
                     std::function<void()> changed);
    ~MediaLinkActions() override;

    MediaLinkActions(const MediaLinkActions&) = delete;
    MediaLinkActions& operator=(const MediaLinkActions&) = delete;
    MediaLinkActions(MediaLinkActions&&) = delete;
    MediaLinkActions& operator=(MediaLinkActions&&) = delete;

    // Adds the items for the media that is missing to `menu`, after a
    // separator; adds nothing while none is.
    void add_menu_items(juce::PopupMenu& menu);
    // Asks for the file to link for the missing file `missing`, as the clips
    // name it.
    void choose_file(const std::filesystem::path& missing);
    // The same from a button, unless a search found several files that fit: then it offers
    // those first.
    void link(const std::filesystem::path& missing, juce::Component& from);
    // Asks for a folder to search for every missing file.
    void search_folder();
    [[nodiscard]] bool searching() const;
    void stop_searching();

private:
    void timerCallback() override;
    [[nodiscard]] std::function<void()> when_here(std::function<void()> action) const;
    void add_candidates(juce::PopupMenu& menu, const MediaRelinkModel::Choice& choice);

    MediaRelinkModel& model_;
    std::function<void(const std::string&)> say_;
    std::function<void()> changed_;
    std::unique_ptr<juce::FileChooser> chooser_;
    // Lets a chooser that outlives this object find that it is gone.
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace evenflow::app
