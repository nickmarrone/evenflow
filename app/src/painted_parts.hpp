// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>
#include <vector>

namespace evenflow::app {

// Something a view draws itself, with no component for it: a Slot, a note, a
// line of the status area.
struct PaintedPart {
    juce::String role; // what it is, such as "slot"
    juce::String name; // what the user would call it
    juce::String value; // what it shows
    juce::Rectangle<int> bounds; // in the view's own coordinates
    std::optional<juce::Colour> colour = {}; // the one the user gave it, or that says what it is
    bool selected = false;
    bool on = false; // lit: playing, clipping
    bool pending = false; // launched, waiting for its boundary

    friend bool operator==(const PaintedPart&, const PaintedPart&) = default;
};

// A view with such parts, which says what it shows and where. The probe of the
// window's tests asks (window_probe.hpp); painting does not depend on it.
class PaintsParts {
public:
    PaintsParts() = default;
    virtual ~PaintsParts() = default;
    PaintsParts(const PaintsParts&) = delete;
    PaintsParts& operator=(const PaintsParts&) = delete;

    [[nodiscard]] virtual std::vector<PaintedPart> painted_parts() const = 0;
};

} // namespace evenflow::app
