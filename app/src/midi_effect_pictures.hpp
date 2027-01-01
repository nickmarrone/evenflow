// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"
#include "part_keys.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/engine/effects.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>
#include <vector>

namespace evenflow::app {

// The pictures on the cards of the MIDI effects (UI-162).

// Two octaves of keys, on which a ring is a note that comes in and a disc one that goes out.
class NoteKeysPicture final : public juce::Component, public PaintsParts {
public:
    // Paints again only if that is not what it shows.
    void show(const ChainModel::MidiNotesView& notes);

    void paint(juce::Graphics& g) override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;

private:
    ChainModel::MidiNotesView notes_;
    int from_ = 60; // the pitch of the lowest key
};

// The steps of an Arpeggiator's pattern (ARP-3): as high as they are loud, with their octave
// under them; a tied one goes on from the one before. A click switches one, a drag up or down
// sets its velocity, and its menu has the rest.
class PatternPicture final : public juce::Component,
                             public PaintsParts,
                             public HasFocusWithin,
                             public juce::SettableTooltipClient {
public:
    PatternPicture();

    struct Step {
        bool on = true;
        int velocity = 100;
        int octave = 0;
        bool tie = false;
        friend bool operator==(const Step&, const Step&) = default;
    };
    // `now`: the step that plays. `used`: there is a pattern; else the steps are fainter.
    void show(std::vector<Step> steps, std::optional<std::size_t> now, bool used);
    // One of ArpeggiatorSetting's values of a step is changed.
    std::function<void(std::size_t setting, double value, Gesture gesture)> on_change;

    void paint(juce::Graphics& g) override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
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
    [[nodiscard]] juce::Rectangle<int> area_of(std::size_t step) const;
    [[nodiscard]] int bar_height(const Step& step) const;
    void change(std::size_t step, std::size_t value, double to, Gesture gesture = {});
    void show_menu(std::size_t step);

    std::vector<Step> steps_;
    std::optional<std::size_t> now_;
    bool used_ = false;
    std::optional<std::size_t> pressed_;
    int velocity_pressed_ = 0; // as it was then
    bool dragged_ = false;
    Gesture gesture_;
    PartKeys keys_{*this, *this, {"step"}, 4};
};

} // namespace evenflow::app
