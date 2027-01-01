// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "part_keys.hpp"
#include "painted_parts.hpp"

#include <evenflow/app/places_model.hpp>
#include <evenflow/app/timeline_layout.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// How a place looks, on the ruler and beside the Grid.
namespace place_flag {

constexpr int height = 21;
[[nodiscard]] int width(const PlacesModel::View& place);
// In the place's colour if it has one; `filled` for the one that matters.
void paint(juce::Graphics& g, juce::Rectangle<int> box, const PlacesModel::View& place,
           bool filled);

} // namespace place_flag

// The places of the Timeline, as flags over its ruler (TLN-14, TLN-15). Beside them the mouse
// goes to the ruler.
//
// By mouse: a click goes there, or lets go of one that is waited for. Dragged it moves, to the
// lines, or freely with Alt held. A right-click has all there is.
//
// By keys, as for the changes of tempo: left and right move the one selected a bar, and with
// Ctrl go to the next one; Return goes there, F2 names it, Delete deletes it.
class PlaceFlags final : public juce::Component, public PaintsParts, public HasFocusWithin {
public:
    struct Surroundings {
        std::function<timeline_layout::Sight()> sight;
        std::function<std::string(engine::Tick)> position_text;
        std::function<engine::Tick(engine::Tick)> snapped;
        std::function<engine::Tick(engine::Tick)> bar_at; // how long the bars are there
        std::function<void(const std::string&)> say;
    };
    PlaceFlags(PlacesModel& model, Surroundings with);
    ~PlaceFlags() override;

    PlaceFlags(const PlaceFlags&) = delete;
    PlaceFlags& operator=(const PlaceFlags&) = delete;
    PlaceFlags(PlaceFlags&&) = delete;
    PlaceFlags& operator=(PlaceFlags&&) = delete;

    // Takes over what has changed.
    void show_state();
    // Selects it, with the keys on it.
    void go_to(engine::PlaceId place);
    // Opens the field for its name.
    void rename(engine::PlaceId place);

    bool hitTest(int x, int y) override;
    void paint(juce::Graphics& g) override;
    std::vector<PaintedPart> painted_parts() const override;
    std::optional<juce::Rectangle<int>> focus_within() const override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    using View = PlacesModel::View;
    [[nodiscard]] const View* selected() const;
    [[nodiscard]] juce::Rectangle<int> bounds_of(const View& place) const;
    [[nodiscard]] const View* place_at(juce::Point<int> at) const;
    [[nodiscard]] juce::String text_of(const View& place) const;
    void select(std::optional<engine::PlaceId> place);
    void open_menu(const View& place);
    void remove(engine::PlaceId place);
    void end_typing(bool take);
    void told();

    PlacesModel& model_;
    Surroundings with_;
    std::vector<View> places_;
    std::optional<engine::PlaceId> selected_;
    std::optional<engine::PlaceId> held_;
    engine::Tick from_ = 0;
    bool dragged_ = false;
    Gesture gesture_;
    std::unique_ptr<juce::TextEditor> typing_;
};

} // namespace evenflow::app
