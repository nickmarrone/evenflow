// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/note_editor_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>

namespace evenflow::app {

// The note editor of a MIDI clip (MID-20, MID-21): bars and beats across, a
// keyboard strip at the left, the notes, and under them a lane showing each
// note's velocity (not yet editable).
//
// It only draws and forwards: NoteEditorModel decides where things are and
// what a double-click does. An edit repaints just the place it changed.
//
// A click in the editor takes the keyboard focus, so that Delete is not for
// the Grid's selected clip (the Grid acts on Delete only while it has the
// focus); the editor does not use keys itself, so Space still plays and
// stops.
//
// The model must outlive the view.
class NoteEditorView final : public juce::Component, public juce::SettableTooltipClient {
public:
    static constexpr int keyboard_width = 52;
    static constexpr int ruler_height = 18;
    static constexpr int lane_height = 44;

    explicit NoteEditorView(NoteEditorModel& model);

    // Called regularly: follows the model, repainting if what is shown has
    // changed.
    void refresh();

    // Told what an edit said, when it was not done.
    std::function<void(std::string)> on_message;

    void resized() override;
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;

private:
    [[nodiscard]] juce::Rectangle<int> notes_area() const;
    [[nodiscard]] juce::Rectangle<int> lane_area() const;
    void paint_notes(juce::Graphics& g, juce::Rectangle<int> clip);
    void paint_lane(juce::Graphics& g, juce::Rectangle<int> clip);
    void paint_keys(juce::Graphics& g, juce::Rectangle<int> clip);
    void paint_ruler(juce::Graphics& g, juce::Rectangle<int> clip);

    NoteEditorModel& model_;
};

} // namespace evenflow::app
