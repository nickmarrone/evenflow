// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "remove_button.hpp"

#include <evenflow/app/browser_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace evenflow::app {

// The browser in the left panel (BRW-1): a field that searches all of it, a button for each
// section, what is found, and what is chosen of it. The arrows choose, also from the field;
// Return or a double click puts it where it belongs, and a drag where the mouse is let go.
class BrowserPanel final : public juce::Component,
                           private juce::ListBoxModel,
                           private juce::KeyListener,
                           private juce::Timer {
public:
    explicit BrowserPanel(BrowserModel& model, BrowserLibrary& library);
    ~BrowserPanel() override;

    BrowserPanel(const BrowserPanel&) = delete;
    BrowserPanel& operator=(const BrowserPanel&) = delete;
    BrowserPanel(BrowserPanel&&) = delete;
    BrowserPanel& operator=(BrowserPanel&&) = delete;

    // The panel is opened, with the keys in the field, or closed.
    void open();
    void close();
    // Chooses what Find has found here, with the keys in the field: Return then puts it where it
    // belongs. It is not played.
    void go_to(const Found& found);

    // The window sets these. Puts it where it belongs by what is selected.
    std::function<void(const BrowserModel::Item&)> on_put;
    // It is dragged there on the screen, let go there, or is dragged no more.
    enum class Drag { over, drop, end };
    std::function<void(Drag, const BrowserModel::Item&, juce::Point<int> screen)> on_drag;
    std::function<void(const std::string&)> on_message;
    // The user chose this one, or chose it again.
    std::function<void(const BrowserModel::Item&)> on_chosen;
    // None is any more: another section, or the panel is closed.
    std::function<void()> on_left;
    [[nodiscard]] const BrowserModel::Item* chosen() const;

    // Under what is told of the one chosen, for what the window adds (BRW-8).
    void set_footer(juce::Component* footer, int height);

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    using Section = BrowserModel::Section;

    void timerCallback() override;
    using juce::Component::keyPressed;
    bool keyPressed(const juce::KeyPress& key, juce::Component* from) override;
    int getNumRows() override { return static_cast<int>(model_.size()); }
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool chosen) override;
    juce::String getNameForRow(int row) override;
    void listBoxItemClicked(int row, const juce::MouseEvent& event) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent& event) override;
    void selectedRowsChanged(int row) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;

    void catch_up(); // unless what is typed has been searched for
    void show_section(Section section);
    void show_found(bool from_the_top);
    void show_details();
    void put(int row);
    void swap(bool on);
    void toggle_favourite(int row);
    void edit_tags();
    void keep_tags(bool keep);
    void show_menu(int row, juce::Rectangle<int> at);
    void show_folders();
    void add_folder();
    void say(const std::string& message);

    BrowserModel& model_;
    BrowserLibrary& library_;
    juce::TextEditor field_;
    RemoveButton clear_;
    std::array<juce::TextButton, BrowserModel::sections> buttons_;
    juce::Label summary_;
    juce::Label remark_;
    juce::ListBox list_{"Found in the browser", this};
    juce::TextButton folder_{"+ Folder"};
    juce::TextButton folders_{"..."};
    juce::TextButton swap_{"Swap with the arrows"};
    juce::Label name_;
    juce::Label about_;
    juce::TextButton put_{"Load"};
    juce::TextButton tags_{"Tags..."};
    juce::TextEditor tag_field_;
    juce::Component* footer_ = nullptr;
    int footer_height_ = 0;
    juce::String searched_;
    std::string chosen_key_; // stays chosen when the list changes
    bool settling_ = false;  // the list is being changed, not chosen from
    bool just_chosen_ = false; // by the mouse button that is down
    std::optional<BrowserModel::Item> dragged_;
    std::unique_ptr<juce::FileChooser> chooser_;
};

} // namespace evenflow::app
