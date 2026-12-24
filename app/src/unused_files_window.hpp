// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tool_window.hpp"

#include <evenflow/app/unused_files_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// *Remove unused files...* (PRJ-51): the files with their sizes, a click ticks one, and what
// is ticked goes to the trash. Where there is none it asks here before it deletes.
class UnusedFilesPage final : public juce::Component, private juce::ListBoxModel {
public:
    explicit UnusedFilesPage(UnusedFilesModel model);

    // Looks again, when the window comes forward.
    void look();

    void resized() override;

private:
    int getNumRows() override;
    juce::String getNameForRow(int row) override;
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;
    void returnKeyPressed(int row) override { switch_tick(row); }
    void switch_tick(int row);
    void show();

    UnusedFilesModel model_;
    juce::Label text_{{}, "Nothing uses these files, also not Undo, a take or the recovery copy."};
    juce::ListBox list_{"Unused files", this};
    juce::TextButton all_{"Tick all"};
    juce::Label message_;
    juce::TextButton cancel_{"Keep them"};
    juce::TextButton remove_{"Move to trash"};
};

using UnusedFilesWindow = ToolWindow<UnusedFilesPage>;

} // namespace evenflow::app
