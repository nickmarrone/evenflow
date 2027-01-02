// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "painted_parts.hpp"
#include "part_keys.hpp"
#include "region_handles.hpp"

#include <evenflow/app/note_editor_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>
#include <vector>

namespace evenflow::app {

// The note editor of a MIDI clip (MID-20 to MID-27): a toolbar, bars and beats
// across, a keyboard strip at the left, the notes, and under them a lane of
// each note's velocity.
//
// The toolbar holds the Grid button (a menu of the grid step: follow the zoom,
// or 1/1 to 1/64, straight or triplet), the Snap toggle (MID-26), and the Preview
// toggle (MID-28, off at first), which sounds notes as they are added, pressed,
// moved or given a velocity. Hold Alt while dragging or double-clicking to
// ignore snapping for that gesture.
//
// Velocity (MID-27): drag the handle at the top of a note's bar in the lane (the
// selected notes change together), or Shift+Alt-drag a note itself, or type a
// value 1 to 127 in the field in the toolbar and press Return (it sets
// the selected notes; it shows their velocity when they share one).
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
// The models must outlive the view.
class NoteEditorView final : public juce::Component,
                             public juce::SettableTooltipClient,
                             public PaintsParts,
                             public HasFocusWithin {
public:
    static constexpr int keyboard_width = 52;
    static constexpr int toolbar_height = 30;
    static constexpr int ruler_height = 18;

    // `clips` has the start, the end and the loop of the clip, which are dragged over the notes.
    NoteEditorView(NoteEditorModel& model, ClipModel& clips);
    // What is kept free under the notes, and how high the lane of the velocities under that is;
    // 0 for none.
    void set_under(int free, int velocities);
    ~NoteEditorView() override;

    // Called regularly: follows the model, repainting if what is shown has
    // changed.
    // Around the selected notes (TED-8).
    [[nodiscard]] bool can_crop() const { return model_.selected_count() > 0; }
    void crop() { apply(model_.crop(model_.view().target)); }
    void refresh();
    // What a tool beside the notes did.
    void show(const NoteEditorModel::Result& result) { apply(result); }

    // Told what an edit said, when it was not done.
    std::function<void(std::string)> on_message;
    // Adds Cut, Copy, Paste and Duplicate to the menu of the notes (NOTE-12).
    std::function<void(juce::PopupMenu&)> on_edit_items;

    void resized() override;
    void paint(juce::Graphics& g) override;
    std::vector<PaintedPart> painted_parts() const override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseMove(const juce::MouseEvent& event) override;
    // The arrows move the notes chosen, or choose the first; with Ctrl they choose the next
    // one, and with Alt they make them longer and shorter. Ctrl+Return adds one, Alt+Return
    // plays from the one chosen, and Ctrl with + and - zooms.
    bool keyPressed(const juce::KeyPress& key) override;
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;

private:
    // Under the ruler (UI-172).
    [[nodiscard]] juce::Rectangle<int> handles_area() const;
    void place_handles();
    [[nodiscard]] juce::Rectangle<int> notes_area() const;
    [[nodiscard]] juce::Rectangle<int> lane_area() const;
    void paint_notes(juce::Graphics& g, juce::Rectangle<int> clip);
    void paint_lane(juce::Graphics& g, juce::Rectangle<int> clip);
    void paint_keys(juce::Graphics& g, juce::Rectangle<int> clip);
    void paint_ruler(juce::Graphics& g, juce::Rectangle<int> clip);
    // Repaints what an edit or a gesture says, and tells what went wrong.
    void apply(const NoteEditorModel::Result& result);
    [[nodiscard]] juce::Point<int> in_notes(const juce::MouseEvent& event) const;

    void show_grid_menu();
    // The tools for the selected notes, or all (NOTE-1 to NOTE-4); at a place of the note area.
    void show_tools_menu(juce::Point<int> at);
    // The transforms (NOTE-5) and the scales (NOTE-9) of that menu.
    void add_transforms(juce::PopupMenu& menu, juce::Point<int> at);
    void add_scales(juce::PopupMenu& menu);
    void add_odds(juce::PopupMenu& menu); // NOTE-6, NOTE-7
    // An item that makes an edit of the clip shown now.
    using Edit = std::function<NoteEditorModel::Result(NoteEditorModel&,
                                                       const NoteEditorModel::Target&)>;
    void add_edit(juce::PopupMenu& menu, const juce::String& name, bool enabled, bool ticked,
                  Edit edit);
    void apply_velocity_text();
    void update_toolbar();

    NoteEditorModel& model_;
    ClipModel& clips_;
    RegionHandles handles_;
    int free_ = 0;
    int lane_height_ = 0;
    juce::TextButton grid_button_;
    juce::ToggleButton snap_button_{"Snap"};
    juce::ToggleButton preview_button_{"Preview"};
    juce::TextEditor velocity_field_;
    ChoiceBox fold_; // NOTE-8
    juce::ToggleButton behind_{"Behind"}; // NOTE-11
    // What is painted beside them: what the button and the field are, and what is selected.
    [[nodiscard]] juce::Rectangle<int> selection_area() const;
    juce::String selection_text_;
    std::optional<int> playing_x_;
    std::vector<NoteEditorModel::Rect> notes_behind_;
    std::vector<NoteEditorModel::Rect> heard_; // outlines where notes are heard (GRV-3)
};

} // namespace evenflow::app
