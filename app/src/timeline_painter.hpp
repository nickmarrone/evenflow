// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/timeline_layout.hpp>
#include <evenflow/app/timeline_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

// Paints a clip of the Timeline (UI-122, UI-123): in every state it differs in shape as well
// as in colour (UI-62).
namespace evenflow::app::parts {

struct TimelineClipPicture {
    const TimelineModel::ClipView& clip;
    engine::Colour colour{};     // its own, or its track's
    std::vector<float> rounds{}; // where its loop comes round
    std::vector<float> gaps{};   // where the device lost some of its sound
    bool large = false;          // in Perform
    double per_tick = 0.0;       // so many points, for its fades
};

// Solid only while it plays, as in the Grid; an outline while its track is with the Grid.
// `area` may reach beyond what is painted: the name stays in the part of `seen`. Under the
// name `contents` paints the sound or the notes into the area it is given, in the colour of
// `g`.
void paint_timeline_clip(juce::Graphics& g, juce::Rectangle<float> area,
                         juce::Rectangle<float> seen, const TimelineClipPicture& picture,
                         const std::function<void(juce::Rectangle<float>)>& contents);

// The waveform or the notes of a clip or a take, in the colour of `g`, over the part of `area`
// that `g` paints.
void paint_clip_contents(juce::Graphics& g, juce::Rectangle<float> area,
                         const TimelineModel& model, const TimelineModel::ClipView& clip,
                         const timeline_layout::Sight& sight);

// The mark of what the device lost (UI-146), which stands on `foot`.
void paint_gap(juce::Graphics& g, juce::Point<float> foot);

} // namespace evenflow::app::parts
