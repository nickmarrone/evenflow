// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "clip_curves.hpp"
#include "control_cell.hpp"
#include "groove_list.hpp"
#include "named_row.hpp"
#include "next_action_editor.hpp"
#include "note_editor_view.hpp"
#include "note_tabs.hpp"
#include "painted_parts.hpp"
#include "region_handles.hpp"
#include "part_keys.hpp"
#include "tab_head.hpp"
#include "typing.hpp"

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/app/waveform_trace.hpp>
#include <evenflow/app/waveform_zoom.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The Clip tab (UI-4, UI-85): the selected clip's settings in columns at the left, and at the
// right an audio clip's waveform with its Anchors, or a MIDI clip's note editor (MID-20),
// which has the width that is left and all of the height.
//
// The view only draws and forwards; ClipModel decides. A field being typed in
// and an open menu are about the clip they were opened for, whatever is
// selected by then. Trouble is said under the settings, never in a dialog
// (UI-22).
//
// The model must outlive the view.
class ClipView final : public juce::Component, public PaintsParts, private juce::Timer {
public:
    // The least height that shows every setting.
    static constexpr int preferred_height = 224;

    ClipView(ClipModel& model, NoteEditorModel& notes, ClipCurvesModel& curves,
             ModulationModel& modulation);
    ~ClipView() override;

    ClipView(const ClipView&) = delete;
    ClipView& operator=(const ClipView&) = delete;
    ClipView(ClipView&&) = delete;
    ClipView& operator=(ClipView&&) = delete;

    // Its notes: whether they are in sight, and whether a component is among them.
    [[nodiscard]] bool shows_notes() const { return editor_.isShowing(); }
    [[nodiscard]] bool within_notes(const juce::Component& other) const
    {
        return &editor_ == &other || editor_.isParentOf(&other);
    }
    void show_notes(const NoteEditorModel::Result& done) { editor_.show(done); }
    // What a menu of the clips that are selected offers of their settings.
    void add_shared_items(juce::PopupMenu& menu);
    void set_notes_edit_items(std::function<void(juce::PopupMenu&)> add)
    {
        editor_.on_edit_items = std::move(add);
    }
    // Crop: to the part of the waveform or the notes that are selected (TED-8).
    [[nodiscard]] bool can_crop() const;
    void crop();
    // Quantize as its button does, while that is in sight (AUD-60).
    [[nodiscard]] bool can_quantize() const;
    void quantize();

    // For the row of the tabs.
    [[nodiscard]] TabHead& head() { return head_; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    std::vector<PaintedPart> painted_parts() const override;

    // A clip whose file is missing (AUD-50) shows why in place of its waveform, with
    // two buttons: choose the file for the clip's missing file, or search a
    // folder for every missing file. The window sets these.
    std::function<void(const std::filesystem::path&)> on_link_file;
    std::function<void()> on_search_folder;

private:
    // An audio clip's waveform, filling in as it is computed (AUD-4).
    //
    // Its Anchors (AUD-22) are drawn as lines. Drag one to slide the audio
    // under it, Shift-drag to move it to another musical position (to the
    // beat; Ctrl-Shift-drag is free); double-click between them to add one;
    // right-click for a menu to add or delete one, set the downbeat or fit
    // to bars. A click chooses an Anchor, or a place between them, for the
    // buttons above it, and a drag from there selects a part, to the beat (with Alt free).
    class Waveform final : public juce::Component,
                           public juce::SettableTooltipClient,
                           public PaintsParts,
                           public HasFocusWithin {
    public:
        explicit Waveform(ClipView& owner) : owner_(owner) { setWantsKeyboardFocus(true); }
        // Shows the clip's, repainting only what differs from before.
        void show(const ClipModel::View& view);
        void paint(juce::Graphics& g) override;
        std::vector<PaintedPart> painted_parts() const override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;
        void mouseDoubleClick(const juce::MouseEvent& event) override;
        // With Shift the arrows select from the place chosen on, and Esc lets go of it.
        // Left and right choose a place, or the Anchor near it; with Alt they drag the
        // Anchor. Return plays from there, and Shift+F10 opens the menu.
        // Ctrl with + and - zooms around the place chosen.
        bool keyPressed(const juce::KeyPress& key) override;
        [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override;
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;
        // With Ctrl it zooms around the pointer, and else it scrolls what is zoomed (UI-171).
        void mouseWheelMove(const juce::MouseEvent& event,
                            const juce::MouseWheelDetails& wheel) override;
        void mouseMove(const juce::MouseEvent& event) override;

        [[nodiscard]] const WaveformZoom& zoom() const { return zoom_; }
        void show_all() { zoomed(zoom_.show_all()); }
        void scroll_by(int pixels) { zoomed(zoom_.scroll_by(pixels)); }

    private:
        // Under the ruler, the rows of the start, the end and the loop; and the waveform under
        // those.
        [[nodiscard]] juce::Rectangle<int> handles_area() const;
        [[nodiscard]] juce::Rectangle<int> wave_area() const;
        // Shows it, if anything changed.
        void zoomed(bool changed);
        [[nodiscard]] juce::Rectangle<int> sight_area() const; // of the bar that says what is
        // Where the line of a place is drawn: one at the very end is still in sight.
        [[nodiscard]] int line_x(double position) const;
        // For what snaps: beats, or the lines between them that the ruler has once it is zoomed.
        [[nodiscard]] double ruled_width() const;
        void drag_edge(const juce::MouseEvent& event);
        [[nodiscard]] int x_of(double position) const;
        [[nodiscard]] double position_of(int x) const;
        // The Anchor whose line is within a few pixels of `x`, if any.
        [[nodiscard]] std::optional<std::size_t> anchor_at(int x) const;

        ClipView& owner_;
        WaveformZoom zoom_;
        ClipModel::Target zoomed_of_;
        RegionHandles handles_;
        std::vector<ClipModel::View::Anchor> anchors_;

        // The Anchor being dragged and what it was when the press began.
        struct Drag {
            std::size_t index = 0;
            bool move = false;
            Gesture gesture;
            ClipModel::Target target;
            engine::Tick tick = 0;
            std::size_t frames = 0;
            double ticks_per_width = 0.0;
        };
        std::optional<Drag> drag_;
        std::optional<double> selects_from_; // while the mouse selects
        std::vector<ClipModel::View::Transient> transients_;
        std::vector<double> cuts_;
        // Where a click is: at a transient near it, unless Alt is held (AUD-59).
        [[nodiscard]] double snapped(const juce::MouseEvent& event) const;
        // Of the slice from cuts_[n] on.
        [[nodiscard]] juce::Rectangle<int> slice_area(std::size_t n) const;
        template <class Marks>
        [[nodiscard]] std::optional<std::size_t> mark_at(const Marks& marks, int x) const;
        // The one whose mark is within a few pixels of `x`, if any.
        [[nodiscard]] std::optional<std::size_t> transient_at(int x) const;
        struct TransientDrag {
            std::size_t index = 0;
            Gesture gesture;
            ClipModel::Target target;
        };
        std::optional<TransientDrag> transient_drag_;

        std::shared_ptr<const engine::WaveformOverview> overview_;
        bool reversed_ = false; // the overview is the file's, from its start
        // Why the clip's file is offline, or empty (AUD-50): there is no
        // waveform to draw then.
        std::string offline_;
        WaveformTrace trace_;
        ClipModel::Markers markers_;
        bool loop_ = false;
        std::optional<engine::Colour> colour_;
        std::vector<ClipModel::RulerMark> ruler_;
        std::optional<double> chosen_;  // the place chosen
        std::optional<int> playing_x_;
    };

    // The place on the waveform that the buttons above it are about.
    struct Chosen {
        double position = 0.0; // 0 to 1
        engine::Tick tick = 0;
        std::optional<std::size_t> anchor; // that is there
        std::size_t anchors = 0;           // that there were, to tell that one came or went
    };

    // The part of the waveform that is selected: where that began, and where it is now.
    struct Part {
        double from = 0.0;
        double to = 0.0;
        friend bool operator==(const Part&, const Part&) = default;
    };
    void select_part(std::optional<Part> part);
    // How time lies in the picture of the clip, for the curve under it.
    [[nodiscard]] std::optional<ClipCurves::Scale> scale();

    // A piece of text the user can click and type over: the name or a position.
    struct TextField {
        explicit TextField(const juce::String& caption, int width = 0)
            : row(caption, text, width)
        {
        }
        TypingLabel text;
        NamedRow row;
        // The clip the editor was opened for.
        ClipModel::Target target;
    };

    void timerCallback() override;
    void refresh();
    // `title` is what a screen reader calls the field.
    void add_field(TextField& field, const juce::String& title,
                   const juce::String& tooltip,
                   std::function<std::string(const ClipModel::Target&, const std::string&)> set);
    void add_button(juce::Button& button, const juce::String& tooltip);
    // A list of settings: `choose` is told the item chosen, from 0, for the clip the list
    // was opened on.
    void add_list(ChoiceBox& list, const juce::String& title, const juce::String& tooltip,
                  const juce::StringArray& items,
                  std::function<std::string(const ClipModel::Target&, std::size_t)> choose);
    // Which grid the groove of this clip is taken against.
    void ask_groove_grid();
    void add_cell(ControlCell& cell, const juce::String& title, const juce::String& tooltip,
                  std::function<std::string(const ClipModel::Target&, double, Gesture)> set);
    void show_text(TextField& field, const std::string& text);
    // What an edit said.
    void done(std::string message);

    // On the button: the clip's colour, and its name.
    void show_colour();
    void show_colours();
    void show_fits();
    // Chooses a place on the waveform; the Anchor there, if one is.
    void choose_place(double position);
    void choose_anchor(std::size_t anchor);
    // After an edit: the same Anchor, or else what is at the same place now.
    void follow_chosen();
    [[nodiscard]] juce::String chosen_text() const;
    [[nodiscard]] juce::Rectangle<int> chosen_area() const;
    [[nodiscard]] juce::Rectangle<int> message_area() const;
    // The menu of the waveform at `position` (0 to 1) of the file, with the
    // Anchor `at` under the pointer, if any.
    // `anchor` and `transient`: those that are there.
    // The commands that find its tempo (AUD-57, AUD-58).
    // The part selected, or the whole clip.
    [[nodiscard]] ClipModel::Part part_or_all() const;
    void add_tempo_items(juce::PopupMenu& menu);
    [[nodiscard]] juce::Rectangle<int> tempo_from_area() const;
    void show_wave_menu(double position, std::optional<std::size_t> anchor,
                        std::optional<std::size_t> transient);
    void show_menu(juce::PopupMenu& menu, juce::Component& under);

    ClipModel& model_;
    NoteEditorModel& notes_;
    ClipCurvesModel& curves_model_;
    ClipModel::View view_;
    std::string message_;

    TabHead head_{"Clip name", "Clip shown", "Kind of clip"};
    TextField name_{"Name"};
    juce::TextButton colour_{"Track's"};
    NamedRow colour_row_{"Colour", colour_};
    ChoiceBox signature_;
    NamedRow signature_row_{"Signature", signature_};
    juce::ToggleButton active_{"Active"};
    juce::ToggleButton declick_{"Declick"};
    juce::ToggleButton reversed_{"Reversed"};

    TextField start_{"Start"};
    TextField end_{"End"};
    juce::ToggleButton loop_{"Loop"};
    TextField loop_start_{"from"};
    TextField loop_length_{"for"};

    juce::ToggleButton stretch_;
    ChoiceBox mode_;
    TextField tempo_{"Tempo"};
    // In Slices (AUD-62, AUD-63).
    ChoiceBox cut_at_;
    NamedRow cut_at_row_{"Cut at", cut_at_};
    TextField slice_length_{"Length"};
    juce::ToggleButton fill_{"Fill"};
    // And what moves them (GRV-6).
    GrooveList groove_;
    ControlCell groove_timing_;
    ControlCell groove_first_;
    ControlCell groove_random_;
    juce::TextButton write_groove_{"Write groove"};
    juce::TextButton halve_{"/2"};
    juce::TextButton double_{"x2"};
    juce::TextButton fit_{"Fit to bars"};
    // Pitch (AUD-43): only a stretched clip in Smooth or Slices has them.
    juce::ToggleButton formants_{"Formants"};
    ControlCell transpose_{"Transpose", ClipModel::transpose_control()};
    ControlCell detune_{"Detune", ClipModel::detune_control()};
    ControlCell gain_{"Gain", ClipModel::gain_control()};

    // Of a clip on the Timeline, in place of what is for launching (UI-129). The curve of a
    // fade is in the row of its length.
    TextField place_{"Position"};
    TextField length_{"Length"};
    TextField fade_in_{"Fade in"};
    TextField fade_out_{"Fade out"};
    TextField curve_in_{""};
    TextField curve_out_{""};
    TextField crossfade_{"Crossfade"};
    ChoiceBox shape_;
    NamedRow shape_row_{"Shape", shape_};

    ChoiceBox launch_mode_;
    NamedRow launch_mode_row_{"Mode", launch_mode_};
    ChoiceBox quantization_;
    NamedRow quantization_row_{"At", quantization_};
    juce::ToggleButton legato_{"Legato"};
    TextField velocity_{"Velocity", 40};
    NextActionEditor next_action_;

    std::optional<Chosen> chosen_;
    std::optional<Part> part_;
    ClipModel::Target part_of_; // the clip that it is of
    juce::TextButton add_anchor_{"Add Anchor here"};
    juce::TextButton downbeat_{"Set downbeat here"};
    juce::TextButton delete_anchor_{"Delete Anchor"};
    juce::TextButton anchors_on_all_{"Anchors on all"};
    // How Quantize is set stays so from clip to clip.
    juce::TextButton quantize_{"Quantize"};
    ChoiceBox quantize_step_;
    juce::TextButton take_groove_{"Groove from this..."};
    TypingLabel quantize_strength_;
    double strength_ = 1.0;
    ControlCell sensitivity_{"Sensitivity", ClipModel::sensitivity_control()};
    Waveform waveform_;
    // For a clip that is offline (AUD-50); in place of the waveform.
    juce::TextButton link_file_{"Link file..."};
    juce::TextButton search_folder_{"Search a folder..."};
    NoteEditorView editor_;
    // Under the waveform or the notes (UI-129).
    ClipCurves curves_;
    // Of a MIDI clip: the pages of its settings.
    NoteTabs tabs_;
    [[nodiscard]] bool shows_own_page() const;
};

} // namespace evenflow::app
