// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/find.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>
#include <vector>

namespace evenflow::app {

// Finds something by part of its name (UI-77): a field, and under it what has that in its
// name, the first of it chosen. The arrows choose another, Return or a click goes there, and
// Escape, or a click elsewhere, closes it and leaves everything as it was.
class FindPanel final : public juce::Component,
                        private juce::KeyListener,
                        private juce::ListBoxModel {
public:
    FindPanel();
    ~FindPanel() override;

    FindPanel(const FindPanel&) = delete;
    FindPanel& operator=(const FindPanel&) = delete;
    FindPanel(FindPanel&&) = delete;
    FindPanel& operator=(FindPanel&&) = delete;

    static constexpr int widest = 520;

    // What has this in its name, and going there. The window sets them.
    std::function<std::vector<Found>(const std::string&)> on_search;
    std::function<void(const Found&)> on_go;
    // It wants another height.
    std::function<void()> on_resize;

    // With the field empty and ready to type in.
    void open();
    void close();
    [[nodiscard]] int wanted_height() const;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    using juce::Component::keyPressed;
    bool keyPressed(const juce::KeyPress& key, juce::Component* from) override;
    int getNumRows() override { return static_cast<int>(found_.size()); }
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool chosen) override;
    juce::String getNameForRow(int row) override;
    void listBoxItemClicked(int row, const juce::MouseEvent& event) override;
    void search();
    void catch_up(); // unless what is typed has been searched for
    void go(int row);

    juce::String searched_;
    juce::TextEditor field_;
    juce::ListBox list_{"Found", this};
    std::vector<Found> found_;
    juce::Component::SafePointer<juce::Component> had_focus_;
};

} // namespace evenflow::app
