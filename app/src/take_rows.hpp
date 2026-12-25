// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/takes_model.hpp>
#include <evenflow/app/timeline_layout.hpp>
#include <evenflow/app/timeline_model.hpp>
#include <evenflow/engine/project.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// The take rows under the rows of the Timeline (UI-147, UI-148): each has a head with its name,
// *Listen* and *Use*, and its takes along the time. As with the Lanes the Timeline says where
// they are.
//
// By mouse a click selects a take and dragging a part of the time in it; a double-click uses it,
// and so does dragging while the tool *Use* is on. By keys the arrows go from take to take and
// from row to row, with Shift they move the end of what is selected and with Alt and Shift its
// start; Return uses it, Delete deletes the take.
class TakeRows {
public:
    static constexpr int start_height = 34;
    static constexpr int most_height = 120;
    static constexpr int gap = 2; // after each

    // What they need of the Timeline.
    struct Surroundings {
        TimelineModel& timeline;
        std::function<timeline_layout::Sight()> sight;
        std::function<std::vector<timeline_layout::Mark>()> marks;
        std::function<engine::Tick(engine::Tick)> snapped;
        std::function<engine::Tick()> step; // of the arrows
        std::function<engine::Tick()> position;
        std::function<juce::String(engine::Tick)> position_text;
        std::function<void(int)> go_along;       // the mouse is so far past an edge
        std::function<void(engine::Tick)> show;  // brings that place into sight
        std::function<bool()> uses;              // whether dragging uses at once
        std::function<void(const std::string&)> say;
        std::function<juce::String(engine::TrackId)> name_of;
        std::function<juce::Colour(engine::TrackId)> colour_of;
        std::function<int()> taller; // than they start, all of them
        std::function<void(int)> set_taller;
        std::function<void()> copy; // what is selected
    };
    TakeRows(TakesModel& model, Surroundings surroundings);
    ~TakeRows();
    TakeRows(const TakeRows&) = delete;
    TakeRows& operator=(const TakeRows&) = delete;
    TakeRows(TakeRows&&) = delete;
    TakeRows& operator=(TakeRows&&) = delete;

    // How much room those under the track's row take, the gaps after them included.
    [[nodiscard]] int room_under(engine::TrackId track) const;
    struct Place {
        engine::TrackId track{};
        int heads_y = 0;
        int strips_y = 0;
    };
    void place(const std::vector<Place>& places, juce::Component& heads, juce::Component& strips);
    // Shows what they have now. True if there are others than were placed.
    bool show_state();
    void repaint_strips();
    // Whether the keys are in one of the rows.
    [[nodiscard]] bool has_focus() const;
    void focus_on(engine::TrackId track, std::size_t row);

private:
    class Head;
    class Strip;
    struct Row;

    [[nodiscard]] int height() const;
    [[nodiscard]] std::vector<std::pair<engine::TrackId, std::size_t>> open_rows() const;
    void open_menu(engine::TrackId track, std::size_t row, juce::Component& at,
                   std::optional<juce::Rectangle<int>> beside);

    TakesModel& model_;
    Surroundings with_;
    std::vector<engine::TrackId> tracks_; // that were placed
    std::vector<std::unique_ptr<Row>> rows_;
};

// The button of a track's takes: three lines, and how many rows there are.
class TakesButton final : public juce::Button {
public:
    TakesButton();
    void show(const juce::String& track, std::size_t rows, bool open);
    [[nodiscard]] int wanted_width() const; // 0 without takes

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override;
    std::size_t count_ = 0;
};

} // namespace evenflow::app
