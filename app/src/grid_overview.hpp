// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"
#include "part_keys.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace evenflow::app {

// The strip above the Grid that shows every track at once (UI-72): which play, wait, are
// muted or clip, and which are in sight. A click on one goes to it, and a drag goes along
// them.
class GridOverview final : public juce::Component, public PaintsParts, public HasFocusWithin {
public:
    struct Track {
        juce::String name;
        juce::Colour colour;
        bool group = false;
        bool plays = false;
        bool waits = false;
        bool muted = false;
        bool clips = false; // its level is over
        friend bool operator==(const Track&, const Track&) = default;
    };
    using Span = std::optional<std::pair<std::size_t, std::size_t>>; // the first and the last

    // Paints again only if that is not what it shows. No span: all are in sight.
    void show(std::vector<Track> tracks, Span in_sight);

    // Told the position of the track.
    std::function<void(std::size_t)> on_click;
    std::function<void(std::size_t)> on_drag;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;
    bool keyPressed(const juce::KeyPress& key) override { return keys_.key_pressed(key); }
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override
    {
        return keys_.bounds();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return handler_for_parts(*this, [this] { return keys_.told(); });
    }

private:
    [[nodiscard]] juce::Rectangle<float> block(std::size_t track) const;

    std::vector<Track> tracks_;
    Span in_sight_;
    PartKeys keys_{*this, *this, {"block"}};
};

} // namespace evenflow::app
