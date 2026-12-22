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

namespace evenflow::app {

// The area at the bottom of the window (UI-4): the selected clip, the selected Scene
// (UI-36), or the selected track's or Main's chain with the LFOs and their mappings
// under it. Selecting a clip or a Scene shows it and selecting a track or Main shows
// its chain, a second click on what is selected already included; the buttons at the
// top switch by hand.
//
// The Grid's model and the views must outlive the area.
class DetailArea final : public juce::Component, private juce::Timer {
public:
    // The least height that shows every property of a clip, and a whole chain
    // with a few LFOs.
    static constexpr int min_height = 24 + ClipView::preferred_height;

    DetailArea(const GridModel& grid, ChainView& chain, ModulationView& modulation,
               ClipView& clip, SceneView& scene);
    ~DetailArea() override;

    DetailArea(const DetailArea&) = delete;
    DetailArea& operator=(const DetailArea&) = delete;
    DetailArea(DetailArea&&) = delete;
    DetailArea& operator=(DetailArea&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    enum class Shown { chain, clip, scene };
    void show(Shown shown);

    const GridModel& grid_;
    ChainView& chain_;
    ModulationView& modulation_;
    ClipView& clip_;
    SceneView& scene_;
    TabButton chain_button_{"Chain"};
    TabButton clip_button_{"Clip"};
    TabButton scene_button_{"Scene"};
    // The selection the area last followed.
    GridModel::Selection selection_;
    std::uint64_t selections_ = 0;
};

} // namespace evenflow::app
