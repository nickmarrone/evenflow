// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "curve_view.hpp"

#include <evenflow/app/lanes_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The open Lanes of the Timeline (UI-126): a head and a curve for each, and under those of a
// track the way to open more. They stand in the Timeline's own columns of heads and of clips;
// the Timeline says where, and keeps the room under a track's row for them.
class LaneRows {
public:
    static constexpr int lane_height = 50;
    static constexpr int least_height = 40;
    static constexpr int most_height = 240;
    static constexpr int more_height = 28; // of the row that opens more
    static constexpr int gap = 2;          // after each

    // What they need of the Timeline.
    struct Surroundings {
        CurveView::Surroundings time; // what is a parameter's own is filled in here
        std::function<void(const std::string&)> say;
        std::function<juce::String(engine::TrackId)> name_of;
        std::function<juce::Colour(engine::TrackId)> colour_of;
        std::function<void()> changed; // which are open, or how high they are
    };
    LaneRows(LanesModel& model, Surroundings surroundings);
    ~LaneRows();
    LaneRows(const LaneRows&) = delete;
    LaneRows& operator=(const LaneRows&) = delete;
    LaneRows(LaneRows&&) = delete;
    LaneRows& operator=(LaneRows&&) = delete;

    // How much room those under the track's row take, the gaps after them included. 0 while
    // they are folded away.
    [[nodiscard]] int room_under(engine::TrackId track);
    // The same for those of Main and the Returns.
    [[nodiscard]] int room_without_row();

    // Which are open now, and where: each goes under the last. `heads` and `curves` are the
    // columns that they are put in.
    struct Place {
        std::optional<engine::TrackId> track{}; // or those without a row
        int heads_y = 0;
        int curves_y = 0;
    };
    void place(const std::vector<Place>& places, juce::Component& heads,
               juce::Component& curves, juce::Component& pinned_heads,
               juce::Component& pinned_curves);
    // Shows what they have now. True if other Lanes are open than were placed.
    bool show_state();
    void repaint_curves();
    // Where the Lane is in its column of heads; none if it is not open.
    [[nodiscard]] juce::Component* head_of(const engine::ModulationDestination& destination);
    void focus_on(const engine::ModulationDestination& destination);

private:
    class Head;
    class More;
    struct Lane;

    [[nodiscard]] std::vector<LanesModel::Open> all_open();
    [[nodiscard]] Lane& lane_for(const engine::ModulationDestination& destination);

    LanesModel& model_;
    Surroundings with_;
    std::vector<std::unique_ptr<Lane>> lanes_;
    std::vector<std::unique_ptr<More>> more_;
    std::optional<PointEditor::Copied> copied_; // from any of them, for any other
    std::vector<LanesModel::Open> placed_;
    std::vector<engine::TrackId> tracks_; // those with a row, as placed
    std::vector<engine::TrackId> unfolded_;
};

// The button of a track's Lanes: a bent line, and how many parameters have automation.
class LanesButton final : public juce::Button {
public:
    LanesButton();
    void show(const juce::String& track, std::size_t automated, bool open);
    [[nodiscard]] int wanted_width() const;

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override;
    std::size_t count_ = 0;
};

} // namespace evenflow::app
