// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "chain_view.hpp"
#include "clip_view.hpp"
#include "look_and_feel.hpp"
#include "scene_view.hpp"
#include "modulation_view.hpp"

#include <evenflow/app/grid_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>

namespace evenflow::app {

// The lower area of the window (UI-80), a tab for each of the selected track's or Main's
// chain, the selected clip, the selected Scene and the selected Source. Selecting a clip
// or a Source shows its tab and selecting a track or Main shows its chain, a second click
// on what is selected already included. Selecting a Scene or an empty Slot leaves the tab
// as it is.
//
// Its upper edge is dragged to make it taller or shorter, and a button makes it fill the
// window (UI-54); the window gives it its height.
//
// The models and the views must outlive the area.
class DetailArea final : public juce::Component, private juce::Timer {
public:
    // The least height that shows every property of a clip.
    static constexpr int min_height = 34 + ClipView::preferred_height;
    static constexpr int wanted_height = 344;

    DetailArea(const GridModel& grid, ChainView& chain, ModulationView& modulation,
               ClipView& clip, SceneView& scene, ModulationModel& sources);

    // The height the user drags the area to, and the button that fills the window.
    std::function<void(int)> on_height_dragged;
    std::function<void()> on_fill;
    void show_filled(bool filled);
    // Keeps up to this much room beside the tabs, for the labels of Patch view (UI-97), and
    // says where it is, in the area's own coordinates.
    juce::Rectangle<int> label_room(int wanted);
    // Whatever is selected.
    void show_chain() { pick(Shown::chain); }
    void show_source() { pick(Shown::source); }
    ~DetailArea() override;

    DetailArea(const DetailArea&) = delete;
    DetailArea& operator=(const DetailArea&) = delete;
    DetailArea(DetailArea&&) = delete;
    DetailArea& operator=(DetailArea&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    enum class Shown { chain, clip, scene, source };

    // The row of the tabs, which is dragged by its free part.
    class Edge final : public juce::Component {
    public:
        explicit Edge(DetailArea& area);
        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;

    private:
        DetailArea& area_;
        int height_ = 0; // the area's, when the drag began
        int from_ = 0;   // where on the screen it began
    };
    void show(Shown shown);
    void pick(Shown shown); // by hand
    void follow();          // what is selected

    const GridModel& grid_;
    ChainView& chain_;
    ModulationView& modulation_;
    ClipView& clip_;
    SceneView& scene_;
    ModulationModel& sources_;
    TabButton chain_button_{"Chain"};
    TabButton clip_button_{"Clip"};
    TabButton scene_button_{"Scene"};
    TabButton source_button_{"Source"};
    // While a Source waits for what it is to move (UI-93).
    juce::TextButton cancel_mapping_{"Cancel mapping"};
    // While a hand holds any control (MOD-25).
    juce::TextButton release_all_{"Release all"};
    juce::TextButton fill_{"Fill"};
    Edge edge_{*this};
    int labels_wanted_ = 0;
    juce::Rectangle<int> labels_;
    // The selection the area last followed.
    GridModel::Selection selection_;
    std::uint64_t selections_ = 0;
    std::uint64_t source_selections_ = 0;
};

} // namespace evenflow::app
