// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "next_action_editor.hpp"
#include "painted_parts.hpp"
#include "places_list.hpp"
#include "sounding_list.hpp"

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/grid_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The panel beside the Grid that says what happens next in it (UI-74): when, on which track
// and what. Under that, how the selected clip is launched and what follows it, which gives
// way where there is no room, and the buttons that stop all clips and drop what waits.
//
// The models must outlive it.
class NextPanel final : public juce::Component, public PaintsParts {
public:
    NextPanel(GridModel& grid, ClipModel& clips);

    // Shows what the models have now: for the Grid's timer.
    void show_state();
    // In Perform (UI-101): the change large, and nothing about the selected clip.
    void show_large(bool large);
    // What still sounds is listed under it there (UI-105). The model must outlive the panel's
    // use of it.
    void list_sounding(PerformModel& model);
    // The places of the Timeline are listed under the change, where there are any (UI-166). The
    // model must outlive the panel's use of it.
    void list_places(PlacesModel& model);
    // Told why an edit was refused, or nothing.
    std::function<void(const std::string&)> on_message;

    void paint(juce::Graphics& g) override;
    void resized() override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;

private:
    [[nodiscard]] bool lists_sounding() const { return sounding_ != nullptr && sounding_->isVisible(); }
    // The change is small in Perform too: something is under it.
    [[nodiscard]] bool shares_room() const;
    [[nodiscard]] bool room_for_clip() const;
    [[nodiscard]] int places_height() const; // with the space under them
    void told(const std::string& message) const;

    [[nodiscard]] juce::Rectangle<int> change_bounds() const;
    [[nodiscard]] juce::String next_track() const; // and how many more change with it
    void paint_large(juce::Graphics& g) const;

    bool large_ = false;
    GridModel& grid_;
    ClipModel& clips_;
    std::optional<GridModel::NextChange> next_;
    ClipModel::View clip_;
    juce::Label mode_name_;
    juce::Label quantization_name_;
    ChoiceBox mode_;
    ChoiceBox quantization_;
    NextActionEditor next_action_;
    std::unique_ptr<SoundingList> sounding_;
    std::unique_ptr<PlacesList> places_;
    juce::TextButton stop_all_{"Stop all clips"};
    juce::TextButton cancel_{"Cancel waiting"};
};

} // namespace evenflow::app
