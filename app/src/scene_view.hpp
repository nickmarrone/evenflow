// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "named_row.hpp"
#include "next_action_editor.hpp"
#include "painted_parts.hpp"
#include "tab_head.hpp"
#include "typing.hpp"
#include "value_slider.hpp"

#include <evenflow/app/grid_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>
#include <vector>

namespace evenflow::app {

// The Scene tab (UI-86): the selected Scene's name, colour, what it sets as its clips start
// (GRID-45), its Next Action (UI-36), and what launching it does to each track. It shows the
// Scene selected last in the Grid, for as long as there is that one.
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

    // For the row of the tabs.
    [[nodiscard]] TabHead& head() { return head_; }

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    // What launching the Scene does to each track.
    class Effects final : public juce::Component, public PaintsParts {
    public:
        struct Row {
            juce::String track;
            std::optional<engine::Colour> colour;
            GridModel::SceneEffect::Does does = GridModel::SceneEffect::Does::stays_silent;
            juce::String what; // it does
            juce::String now;  // plays there
            friend bool operator==(const Row&, const Row&) = default;
        };
        void show(std::vector<Row> rows);
        void paint(juce::Graphics& g) override;
        std::vector<PaintedPart> painted_parts() const override;

    private:
        // Where each row stands that there is room for.
        [[nodiscard]] std::vector<juce::Rectangle<int>> places() const;
        std::vector<Row> rows_;
    };

    void timerCallback() override;
    void show_state();
    // The position of the Scene shown.
    [[nodiscard]] std::optional<std::size_t> scene() const;
    void change_time_signature(Gesture gesture);
    void show_colours();

    GridModel& grid_;
    engine::SceneId shown_{};
    TabHead head_{"Scene", "Scene shown", "Which Scene"};
    TypingLabel name_;
    engine::SceneId typed_for_{};
    juce::TextButton colour_{"Default"};
    NamedRow name_row_{"Name", name_};
    NamedRow colour_row_{"Colour", colour_};
    juce::TextButton launch_{"Launch"};
    juce::TextButton capture_{"Capture playing clips"};
    juce::ToggleButton sets_tempo_;
    ValueSlider tempo_;
    juce::Label ignored_;
    juce::ToggleButton sets_signature_;
    ValueSlider numerator_;
    juce::Label over_;
    ChoiceBox denominator_;
    NextActionEditor next_action_;
    Effects effects_;
};

} // namespace evenflow::app
