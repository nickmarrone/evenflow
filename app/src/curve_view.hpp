// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"
#include "part_keys.hpp"

#include <evenflow/app/clip_curves_model.hpp>
#include <evenflow/app/look.hpp>
#include <evenflow/app/point_editor.hpp>
#include <evenflow/app/timeline_layout.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// A curve of points over time, from the lowest value at the foot to the highest (AUT-12,
// AUT-13). What it is a curve of, its owner knows.
//
// By mouse:
//   - A double-click adds a point, or deletes the one that is there. A click selects one, with
//     Ctrl to those selected and with Shift all up to it, and a drag from an empty place those
//     in a rectangle.
//   - A point is dragged, with all selected, in time by the grid and in value; ten times finer
//     in value with Shift, and off the grid with Alt.
//   - With Alt held a line is bent by dragging it up or down, and a double-click makes it
//     straight.
//   - A right-click on a point has Hold, its position and value to type, and Delete.
//
// By keys: with Ctrl, or while none is selected, left and right go from point to point.
// Otherwise the arrows move those selected by a step or a hundredth, with Shift a tenth of
// that in value. Ctrl+Return adds a point a step after, Return types where a point is, Delete
// deletes, Ctrl+A selects all, and Esc lets go.
class CurveView final : public juce::Component, public PaintsParts, public HasFocusWithin {
public:
    using Tick = engine::Tick;
    using Points = engine::AutomationPoints;

    // The time it lies in, and the words for what is in it.
    struct Surroundings {
        std::function<timeline_layout::Sight()> sight;
        // In place of that where time does not go evenly: between a tick and points from the
        // left edge, both ways.
        std::function<double(double)> x_of{};
        std::function<double(double)> tick_at{};
        std::function<std::vector<timeline_layout::Mark>()> marks;
        std::function<Tick(Tick)> snapped;
        std::function<Tick()> step; // of the arrows
        std::function<std::string(Tick)> position_text;
        std::function<std::optional<Tick>(const std::string&)> position_of;
        std::function<std::string(double)> value_text; // in the Destination's own units
        std::function<std::optional<double>(const std::string&)> value_of;
        // Keeps the points, as an edit of that name. What comes of it is shown.
        std::function<void(const Points&, const char* name)> keep;
        // The mouse is so far past an edge.
        std::function<void(int)> go_along;
        std::function<bool()> draws;   // whether dragging draws (AUT-14)
        std::function<Tick()> position; // where Paste puts it
        std::function<void(PointEditor::Copied)> copy;
        std::function<const PointEditor::Copied*()> copied; // null for nothing
        std::function<void(const std::string&)> say;
    };

    explicit CurveView(Surroundings surroundings);
    ~CurveView() override;
    CurveView(const CurveView&) = delete;
    CurveView& operator=(const CurveView&) = delete;
    CurveView(CurveView&&) = delete;
    CurveView& operator=(CurveView&&) = delete;

    struct Shown {
        Points points{};
        engine::DestinationRange range{};
        double level = 0.0;           // where there are no points
        bool counts = true;           // or it is faint
        bool waits = false;           // for something else sets the value: dashed
        std::optional<double> hand{}; // where that is, if it is a hand
        std::optional<look::Colour> colour{}; // of the line, if it has its own
        // Curves of other notes behind it, and the time that it can have points in (MPE-4).
        std::vector<ClipCurvesModel::NoteLine> others{};
        std::optional<std::pair<Tick, Tick>> within{};
        bool middle = false; // there is a line where the value is 0, halfway up
        friend bool operator==(const Shown&, const Shown&) = default;
    };
    void show(const Shown& shown);
    [[nodiscard]] const PointEditor& editor() const noexcept { return editor_; }

    void paint(juce::Graphics& g) override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void mouseMove(const juce::MouseEvent& event) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void resized() override { end_typing(false); }

private:
    enum class Hold { none, pressed, points, line, rectangle, frame, stroke };
    struct Typing;

    [[nodiscard]] double x_of(Tick tick) const;
    [[nodiscard]] Tick tick_at(int x) const;
    [[nodiscard]] Tick nearest_tick(double x) const;
    [[nodiscard]] float y_of(double travel) const;
    [[nodiscard]] double travel_at(int y) const;
    [[nodiscard]] double travel_in(double points) const; // of the height
    [[nodiscard]] std::optional<std::size_t> point_at(juce::Point<int> at) const;
    // The point before the line that is there.
    [[nodiscard]] std::optional<std::size_t> line_at(juce::Point<int> at) const;
    [[nodiscard]] juce::Rectangle<int> bounds_of(std::size_t point) const;
    // Around the time selected, and what is dragged at it.
    [[nodiscard]] std::optional<juce::Rectangle<int>> frame_bounds() const;
    struct Grip {
        PointEditor::Handle handle;
        const char* name;
        juce::Rectangle<int> bounds;
    };
    [[nodiscard]] std::vector<Grip> grips() const;
    [[nodiscard]] std::optional<Grip> grip_at(juce::Point<int> at) const;
    void draw_to(const juce::MouseEvent& event);
    void add_commands(juce::PopupMenu& menu);
    void copy();
    void cut();
    void paste();
    [[nodiscard]] std::string text_of(std::size_t point) const;
    [[nodiscard]] juce::Path line(int from_x, int to_x) const;
    void keep(bool changed, const char* name);
    void open_menu(std::optional<std::size_t> point);
    void type_point(std::size_t point);
    void end_typing(bool take);
    void told();

    Surroundings with_;
    PointEditor editor_;
    Shown shown_;
    Hold hold_ = Hold::none;
    std::optional<std::size_t> pressed_; // the point or line under the mouse
    juce::Point<int> from_;
    Tick from_tick_ = 0;
    juce::Point<int> to_;
    int last_y_ = 0;
    double up_ = 0.0; // so far has it been dragged, as a travel
    bool in_time_ = false; // it has been moved in time too, and not only in value
    std::unique_ptr<Typing> typing_;
};

} // namespace evenflow::app
