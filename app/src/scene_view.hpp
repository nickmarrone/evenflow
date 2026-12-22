// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "next_action_editor.hpp"
#include "value_slider.hpp"

#include <evenflow/app/grid_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace evenflow::app {

// The launch properties of a Scene (UI-36), in the detail area: the tempo and the time
// signature it sets as its clips start (GRID-45), each of which it has or leaves alone. It
// shows the Scene selected last in the Grid, for as long as there is that one.
//
// The Grid's model must outlive the view.
class SceneView final : public juce::Component, private juce::Timer {
public:
    explicit SceneView(GridModel& grid);
    ~SceneView() override;

    SceneView(const SceneView&) = delete;
    SceneView& operator=(const SceneView&) = delete;
    SceneView(SceneView&&) = delete;
    SceneView& operator=(SceneView&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void show_state();
    // The position of the Scene shown.
    [[nodiscard]] std::optional<std::size_t> scene() const;
    void change_time_signature(Gesture gesture);

    GridModel& grid_;
    engine::SceneId shown_{};
    juce::Label heading_;
    juce::ToggleButton sets_tempo_{"Tempo"};
    ValueSlider tempo_;
    juce::Label ignored_;
    juce::ToggleButton sets_signature_{"Time signature"};
    ValueSlider numerator_;
    juce::Label over_;
    ChoiceBox denominator_;
    NextActionEditor next_action_;
};

} // namespace evenflow::app
