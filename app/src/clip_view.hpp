// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "note_editor_view.hpp"
#include "painted_parts.hpp"
#include "value_slider.hpp"

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/app/waveform_trace.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The selected clip in the detail area (UI-4): its properties at the left
// and, for an audio clip, its waveform at the right with the part that plays
// and the loop marked. A MIDI clip has its two rows of properties above the
// note editor (MID-20), which takes the full width, so it needs more height:
// wanted_height().
//
// The view only draws and forwards; ClipModel decides. A field being typed in
// and an open menu are about the clip they were opened for, whatever is
// selected by then. Trouble is said under the properties, never in a dialog
// (UI-22).
//
// The model must outlive the view.
class ClipView final : public juce::Component, public PaintsParts, private juce::Timer {
public:
    // The least height that shows every property.
    static constexpr int preferred_height = 194;

    // The height of the detail area while a MIDI clip is selected: tall enough
    // for the note editor (a ruler, a dozen or so rows of pitch, the velocity
    // lane).
    static constexpr int midi_height = 344;

    ClipView(ClipModel& model, NoteEditorModel& notes);
    ~ClipView() override;

    ClipView(const ClipView&) = delete;
    ClipView& operator=(const ClipView&) = delete;
    ClipView(ClipView&&) = delete;
    ClipView& operator=(ClipView&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;
    std::vector<PaintedPart> painted_parts() const override;

    // How tall the detail area would like to be for what is selected. When it
    // changes, on_wanted_height_changed is called, for the window to lay out.
    [[nodiscard]] int wanted_height() const noexcept
    {
        return view_.shown && view_.midi ? midi_height : preferred_height;
    }
    std::function<void()> on_wanted_height_changed;
    // A clip whose file is missing (AUD-50) shows why over its waveform, with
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
    // to bars.
    class Waveform final : public juce::Component, public PaintsParts {
    public:
        explicit Waveform(ClipView& owner) : owner_(owner) {}
        // Shows the clip's, repainting only what differs from before.
        void show(const ClipModel::View& view);
        void paint(juce::Graphics& g) override;
        std::vector<PaintedPart> painted_parts() const override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;
        void mouseDoubleClick(const juce::MouseEvent& event) override;

    private:
        [[nodiscard]] int x_of(double position) const;
        [[nodiscard]] double position_of(int x) const;
        // The Anchor whose line is within a few pixels of `x`, if any.
        [[nodiscard]] std::optional<std::size_t> anchor_at(int x) const;

        ClipView& owner_;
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

        std::shared_ptr<const engine::WaveformOverview> overview_;
        // Why the clip's file is offline, or empty (AUD-50): there is no
        // waveform to draw then.
        std::string offline_;
        WaveformTrace trace_;
        ClipModel::Markers markers_;
        bool loop_ = false;
    };

    // A piece of text the user can click and type over: the name or a position.
    struct TextField {
        juce::Label caption;
        juce::Label text;
        // The clip the editor was opened for.
        ClipModel::Target target;
    };

    void timerCallback() override;
    void refresh();
    // `title` is what a screen reader calls the field.
    void add_field(TextField& field, const juce::String& caption, const juce::String& title,
                   const juce::String& tooltip,
                   std::function<std::string(const ClipModel::Target&, const std::string&)> set);
    void add_button(juce::Button& button, const juce::String& tooltip);
    void show_text(TextField& field, const std::string& text);
    // What an edit said.
    void done(std::string message);

    void show_colours();
    void show_signatures();
    void show_quantizations();
    void show_modes();
    void show_fits();
    // The menu of the waveform at `position` (0 to 1) of the file, with the
    // Anchor `at` under the pointer, if any.
    void show_anchor_menu(double position, std::optional<std::size_t> at);
    void show_menu(juce::PopupMenu& menu, juce::Component& under);

    ClipModel& model_;
    ClipModel::View view_;
    std::string message_;

    TextField name_;
    TextField start_;
    TextField end_;
    TextField loop_start_;
    TextField loop_length_;
    TextField tempo_;
    juce::TextButton halve_{"/2"};
    juce::TextButton double_{"x2"};
    juce::TextButton fit_{"Fit to bars"};
    juce::TextButton colour_{"Colour"};
    juce::TextButton signature_;
    juce::TextButton quantization_;
    juce::TextButton mode_;
    juce::ToggleButton active_{"Active"};
    juce::ToggleButton loop_{"Loop"};
    juce::ToggleButton stretch_{"Stretch"};
    juce::ToggleButton declick_{"Declick"};
    juce::Label gain_caption_;
    ValueSlider gain_;
    ClipModel::Target gain_target_;
    // Pitch (AUD-43): only a stretched clip in High quality has them.
    juce::Label transpose_caption_;
    ValueSlider transpose_;
    ClipModel::Target transpose_target_;
    juce::Label detune_caption_;
    ValueSlider detune_;
    ClipModel::Target detune_target_;
    juce::ToggleButton formants_{"Keep formants"};
    Waveform waveform_;
    // For a clip that is offline (AUD-50); over the waveform.
    juce::TextButton link_file_{"Link file..."};
    juce::TextButton search_folder_{"Search a folder..."};
    NoteEditorView editor_;
};

} // namespace evenflow::app
