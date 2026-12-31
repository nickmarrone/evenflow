// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "chain_view.hpp"
#include "clip_view.hpp"
#include "controller_map_view.hpp"
#include "cv_view.hpp"
#include "look_and_feel.hpp"
#include "scene_view.hpp"
#include "modulation_view.hpp"
#include "perform_view.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/window_frame.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>

namespace evenflow::app {

// The lower area of the window (UI-80), a tab for each of the selected track's or Main's
// chain, its CV, the selected clip and the selected Scene. The CV tab shows all the modules
// (TOOL-32), or the settings and the mappings of the selected Source. Selecting a clip
// or a Source shows its tab and selecting a track or Main shows its chain, a second click
// on what is selected already included. Selecting a Scene or an empty Slot leaves the tab
// as it is.
//
// Its upper edge is dragged to make it taller or shorter, and a button makes it fill the
// window (UI-54); the window gives it its height.
//
// In Perform it has two others in their place (UI-103), the selected track's controls and its
// Devices, and stays at the one that was picked. Either has the mappings of controllers beside
// them, while those are made.
//
// The models and the views must outlive the area.
class DetailArea final : public juce::Component, private juce::Timer {
public:
    // The least height that shows every property of a clip.
    static constexpr int tabs_height = 34;
    static constexpr int min_height = tabs_height + ClipView::preferred_height;
    static constexpr int wanted_height = 344;
    // And in Perform.
    static constexpr int min_height_in_perform = tabs_height + PerformView::min_height;
    static constexpr int wanted_height_in_perform = tabs_height + PerformView::wanted_height;

    DetailArea(const GridModel& grid, ChainView& chain, CvView& cv, ModulationView& modulation,
               ClipView& clip, SceneView& scene, PerformView& perform, ModulationModel& sources, ControllerMapView& mappings,
               ControllerMapModel& controllers);

    void show_layout(WindowLayout layout);

    // The height the user drags the area to, and the button that fills the window.
    std::function<void(int)> on_height_dragged;
    std::function<void()> on_fill;
    void show_filled(bool filled);
    // Keeps up to this much room beside the tabs, for the labels of Patch view (UI-97), and
    // says where it is, in the area's own coordinates.
    juce::Rectangle<int> label_room(int wanted);
    // Whatever is selected. In Perform its Devices are what there is of a chain, and no tab
    // is a Source's.
    void show_chain() { pick(in_perform() ? Shown::devices : Shown::chain); }
    // All the modules, and one that the rest of the window leads to.
    void show_modules() { pick(Shown::modules); }
    [[nodiscard]] bool shows_source() const noexcept { return shown_ == Shown::source; }
    void show_source()
    {
        if (!in_perform()) {
            pick(Shown::source);
        }
    }
    ~DetailArea() override;

    DetailArea(const DetailArea&) = delete;
    DetailArea& operator=(const DetailArea&) = delete;
    DetailArea(DetailArea&&) = delete;
    DetailArea& operator=(DetailArea&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    enum class Shown { chain, clip, scene, modules, source, controls, devices, mappings };
    [[nodiscard]] bool in_perform() const { return layout_ == WindowLayout::perform; }

    // The row of the tabs, which is dragged by its free part.
    class Edge final : public juce::Component {
    public:
        explicit Edge(DetailArea& area);
        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        bool keyPressed(const juce::KeyPress& key) override; // up and down

    private:
        DetailArea& area_;
        int height_ = 0; // the area's, when the drag began
        int from_ = 0;   // where on the screen it began
    };
    void show(Shown shown);
    void pick(Shown shown); // by hand
    void follow();          // what is selected
    void name_fill();
    void show_picked(Shown shown); // the tab of it, but not in Perform

    const GridModel& grid_;
    ChainView& chain_;
    CvView& cv_;
    ModulationView& modulation_;
    ClipView& clip_;
    SceneView& scene_;
    PerformView& perform_;
    ModulationModel& sources_;
    ControllerMapView& mappings_;
    ControllerMapModel& controllers_;
    Shown before_mappings_ = Shown::chain; // where it goes back to
    TabButton chain_button_{"Chain"};
    TabButton clip_button_{"Clip"};
    TabButton scene_button_{"Scene"};
    TabButton source_button_{"CV"};
    TabButton controls_button_{"Controls"};
    TabButton devices_button_{"Devices"};
    TabButton mappings_button_{"Mappings"}; // while controllers are mapped (UI-158)
    WindowLayout layout_ = WindowLayout::build;
    Shown shown_ = Shown::chain;
    Shown cv_shown_ = Shown::modules; // or the settings of one, in the CV tab
    Shown in_other_ = Shown::controls; // the tab of the layout that is not shown
    juce::TextButton modules_button_{"All modules"}; // from one back to all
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
    std::optional<engine::ClipId> clip_picked_; // GridModel::selected_clip()
    std::uint64_t selections_ = 0;
    std::uint64_t source_selections_ = 0;
    bool maps_from_modules_ = false; // what waits for a control was picked among the strips
};

} // namespace evenflow::app
