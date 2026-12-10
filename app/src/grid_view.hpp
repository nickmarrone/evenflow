// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/grid_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace evenflow::app {

// The Grid (UI-1, UI-3): a column per track with a Slot per Scene, and the
// track's stop control under each column (GRID-3).
//
//   - Click a filled Slot to launch its clip.
//   - Click a Scene's control, to the right of its row, to launch the whole
//     row (GRID-10); it shows the Scene's number and name (GRID-12).
//   - Click an empty Slot, or drop a WAV file on any Slot, to import into it.
//   - Right-click a Slot to import into it, remove its clip, or set the
//     clip's launch quantization (TR-11).
//
// The playing Slot is highlighted, with a bar showing how far through the
// clip it is; a launched Slot blinks until its quantization boundary
// (GRID-5). A file that cannot be imported is explained under the Grid,
// never in a dialog (UI-22).
//
// The model must outlive the view.
class GridView final : public juce::Component,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer {
public:
    // The Grid's columns, which the mixer strips below it line up with.
    static constexpr int margin = 8;
    static constexpr int column_width = 170;
    static constexpr int gap = 3;

    explicit GridView(GridModel& model);
    ~GridView() override;

    GridView(const GridView&) = delete;
    GridView& operator=(const GridView&) = delete;
    GridView(GridView&&) = delete;
    GridView& operator=(GridView&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    struct Cell {
        std::size_t track = 0;
        std::size_t scene = 0;
    };

    void timerCallback() override;
    [[nodiscard]] juce::Rectangle<int> slot_bounds(Cell cell) const;
    [[nodiscard]] std::optional<Cell> cell_at(juce::Point<int> point) const;
    [[nodiscard]] juce::Rectangle<int> scene_bounds(std::size_t scene) const;
    [[nodiscard]] std::optional<std::size_t> scene_at(juce::Point<int> point) const;
    void choose_file(Cell cell);
    void import(Cell cell, const juce::File& file);
    void show_menu(Cell cell);

    GridModel& model_;
    std::vector<std::unique_ptr<juce::TextButton>> stop_buttons_;
    juce::Label message_;
    std::unique_ptr<juce::FileChooser> chooser_;
};

} // namespace evenflow::app
