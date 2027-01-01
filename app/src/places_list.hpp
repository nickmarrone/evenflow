// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"
#include "part_keys.hpp"

#include <evenflow/app/places_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <optional>
#include <vector>

namespace evenflow::app {

// *Go to* beside the Grid (UI-166): the places of the Timeline as flags, in as many lines as
// there is room for, and how many more. The one it plays in is filled.
//
// A click goes there, or lets go of one that is waited for. By keys the arrows go from one to
// the next, and Return goes there.
//
// The model must outlive the list.
class PlacesList final : public juce::Component, public PaintsParts, public HasFocusWithin {
public:
    explicit PlacesList(PlacesModel& model);

    // Takes over what has changed: for the Grid's timer. True if it may need other room now.
    bool refresh();
    [[nodiscard]] bool empty() const noexcept { return places_.empty(); }
    // So high that all of them are in sight, or `most` at the most; 0 without places.
    [[nodiscard]] int height_for(int width, int most) const;

    void paint(juce::Graphics& g) override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;
    void mouseDown(const juce::MouseEvent& event) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void focusGained(FocusChangeType cause) override;

private:
    // Where each goes at this width, without regard to the height.
    [[nodiscard]] std::vector<juce::Rectangle<int>> laid_out(int width) const;
    // Those there is room for.
    [[nodiscard]] std::vector<juce::Rectangle<int>> in_sight() const;

    PlacesModel& model_;
    std::vector<PlacesModel::View> places_;
    std::optional<engine::PlaceId> here_; // it plays in this one, or stands there
    PartKeys keys_;
};

} // namespace evenflow::app
