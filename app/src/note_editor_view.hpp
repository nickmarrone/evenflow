// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/note_editor_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>

namespace evenflow::app {

// The note editor of a MIDI clip (MID-20 to MID-25): bars and beats across, a
// keyboard strip at the left, the notes, and under them a lane showing each
// note's velocity (not yet editable).
//
// It only draws and forwards: NoteEditorModel decides where things are and
// what a click, a drag or a key does. Mouse: a click selects a note, Shift-click
// adds it to the selection or takes it out, dragging on empty space draws a
// rectangle, dragging a note moves the selected notes (Ctrl, or Cmd on a Mac,
// held copies them), dragging a note's left or right edge resizes the selected
// notes, a double-click adds or deletes a note.
//
// Keys, while the editor has the focus: Ctrl/Cmd+A selects all notes, Escape
// ends a drag or else clears the selection, Left and Right move the selected
// notes a grid step, Up and Down a semitone (Shift: an octave), Delete and
// Backspace delete the selected notes. A click in the editor takes the focus,
// so Delete never reaches the Grid's selected clip (the Grid acts on Delete
// only while it has the focus; the keys here are tried first). Keys that are
// not used here, such as Space, go on to the window's key mappings.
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
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseMove(const juce::MouseEvent& event) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;

private:
    [[nodiscard]] juce::Rectangle<int> notes_area() const;
    [[nodiscard]] juce::Rectangle<int> lane_area() const;
    void paint_notes(juce::Graphics& g, juce::Rectangle<int> clip);
    void paint_lane(juce::Graphics& g, juce::Rectangle<int> clip);
    void paint_keys(juce::Graphics& g, juce::Rectangle<int> clip);
    void paint_ruler(juce::Graphics& g, juce::Rectangle<int> clip);
    // Repaints what an edit or a gesture says, and tells what went wrong.
    void apply(const NoteEditorModel::Result& result);
    [[nodiscard]] juce::Point<int> in_notes(const juce::MouseEvent& event) const;

    NoteEditorModel& model_;
};

} // namespace evenflow::app
