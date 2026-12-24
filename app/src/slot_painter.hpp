// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/grid_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>
#include <vector>

// Paints the parts of the Grid (UI-70 to UI-73): in every state they differ in shape as
// well as in colour (UI-62).
namespace evenflow::app::parts {

// The control Add notes at the right of a Slot (GRID-76).
inline constexpr int add_notes_width = 25;

// Solid only while it plays, dashed while it waits. Large in Perform (UI-100): the name 22
// points high, and the signs under it.
void paint_slot(juce::Graphics& g, juce::Rectangle<float> area, const GridModel::SlotView& slot,
                bool group, bool selected, bool large = false);

struct ScenePicture {
    juce::String number;
    juce::String name;
    juce::String time; // the tempo and the time signature that it sets
    std::optional<engine::Colour> colour;
    bool plays = false;
    bool waits = false;
    juce::String left; // until it starts
    bool selected = false;
    friend bool operator==(const ScenePicture&, const ScenePicture&) = default;
};
void paint_scene(juce::Graphics& g, juce::Rectangle<float> area, const ScenePicture& scene,
                 bool large = false);

// The sign of a clip that plays backwards, a double arrow 11 points wide, from its left edge's
// middle.
void paint_reversed_sign(juce::Graphics& g, juce::Point<float> left);

// The name of a track, Group, Return or Main over its column.
struct HeadPicture {
    juce::String name;
    engine::Colour colour{};
    struct Group {
        engine::Colour colour{};
        bool goes_on = false; // to the next column
        friend bool operator==(const Group&, const Group&) = default;
    };
    std::vector<Group> groups; // that it is in, the outermost first
    bool selected = false;
    int room_left = 0;  // for a triangle
    int room_right = 0; // for a stop button
    friend bool operator==(const HeadPicture&, const HeadPicture&) = default;
};
void paint_head(juce::Graphics& g, juce::Rectangle<float> area, const HeadPicture& head,
                bool large = false);

// The sign for launch and for what plays: a triangle, only its outline while nothing does.
void paint_play_sign(juce::Graphics& g, juce::Point<float> left, float size, juce::Colour colour,
                     bool solid);

} // namespace evenflow::app::parts
