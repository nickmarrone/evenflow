// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/note_curves.hpp>

#include <juce_graphics/juce_graphics.h>

namespace evenflow::app {

// A note's curve (MPE-4) as it is played, for a note that is so long: `x_of` takes a tick of the
// note, and `y_of` a value. Each step holds until the next, and on a slope they are close.
template <typename X, typename Y>
juce::Path note_line(const engine::NoteCurves& curves, engine::NoteExpressionKind kind,
                     engine::Tick length, const X& x_of, const Y& y_of)
{
    juce::Path path;
    float y = y_of(curves.value_at(kind, 0));
    path.startNewSubPath(x_of(0), y);
    for (const engine::NoteCurves::Step& step : curves.steps()) {
        if (step.kind != kind || step.tick <= 0) {
            continue;
        }
        if (step.tick >= length) {
            break;
        }
        const float x = x_of(step.tick);
        path.lineTo(x, y);
        y = y_of(step.value);
        path.lineTo(x, y);
    }
    path.lineTo(x_of(length), y);
    return path;
}

} // namespace evenflow::app
