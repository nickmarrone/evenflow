// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "note_editor_view.hpp"
#include "value_slider.hpp"

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/waveform_trace.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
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
class ClipView final : public juce::Component, private juce::Timer {
public:
    // The least height that shows every property.
    static constexpr int preferred_height = 132;

    // The height of the detail area while a MIDI clip is selected: tall enough
    // for the note editor (a ruler, a dozen or so rows of pitch, the velocity
    // lane).
    static constexpr int midi_height = 320;

    ClipView(ClipModel& model, NoteEditorModel& notes);
    ~ClipView() override;

    ClipView(const ClipView&) = delete;
    ClipView& operator=(const ClipView&) = delete;
    ClipView(ClipView&&) = delete;
    ClipView& operator=(ClipView&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

    // How tall the detail area would like to be for what is selected. When it
    // changes, on_wanted_height_changed is called, for the window to lay out.
    [[nodiscard]] int wanted_height() const noexcept
    {
        return view_.shown && view_.midi ? midi_height : preferred_height;
    }
    std::function<void()> on_wanted_height_changed;

private:
    // An audio clip's waveform, filling in as it is computed (AUD-4).
    class Waveform final : public juce::Component {
    public:
        Waveform() { setInterceptsMouseClicks(false, false); }
        // Shows the clip's, repainting only what differs from before.
        void show(const ClipModel::View& view);
        void paint(juce::Graphics& g) override;

    private:
        [[nodiscard]] int x_of(double position) const;

        std::shared_ptr<const engine::WaveformOverview> overview_;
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
    void add_field(TextField& field, const juce::String& caption, const juce::String& tooltip,
                   std::function<std::string(const ClipModel::Target&, const std::string&)> set);
    void add_button(juce::Button& button, const juce::String& tooltip);
    void show_text(TextField& field, const std::string& text);
    // What an edit said.
    void done(std::string message);

    void show_colours();
    void show_signatures();
    void show_quantizations();
    void show_modes();
    void show_menu(juce::PopupMenu& menu, juce::Component& under);

    ClipModel& model_;
    NoteEditorModel& notes_;
    ClipModel::View view_;
    std::string message_;

    TextField name_;
    TextField start_;
    TextField end_;
    TextField loop_start_;
    TextField loop_length_;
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
    Waveform waveform_;
    NoteEditorView editor_;
};

} // namespace evenflow::app
