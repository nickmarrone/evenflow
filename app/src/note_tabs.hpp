// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "control_cell.hpp"
#include "named_row.hpp"

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/note_editor_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// The pages at the left of a MIDI clip (UI-161): the clip's own settings, which are the Clip
// tab's to show, its scale (NOTE-9), the tools for its notes (NOTE-1 to NOTE-7), and making
// notes (NOTE-10). It covers the settings' part of the tab, and lets the mouse through where it
// shows nothing.
//
// The tools are for the selected notes, or for all without any. Their settings are the
// NoteEditorModel's, which the menu of the notes uses too.
//
// The model must outlive it.
class NoteTabs final : public juce::Component {
public:
    enum class Page : std::uint8_t { clip, scale, groove, tools, make };
    static constexpr int tabs_height = 24;

    NoteTabs(NoteEditorModel& model, ModulationModel& modulation);

    [[nodiscard]] Page page() const noexcept { return page_; }
    // Right of the tabs, for what an edit said.
    [[nodiscard]] juce::Rectangle<int> message_area() const;
    // Shows what the model has now.
    void refresh();

    // Another page was chosen.
    std::function<void()> on_page;
    // Told what an edit did.
    std::function<void(const NoteEditorModel::Result&)> on_result;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    using Model = NoteEditorModel;
    using Target = Model::Target;
    static constexpr int pages = 5;

    void show(Page page);
    // Puts it on a page.
    void add(Page page, juce::Component& control, const juce::String& title,
             const juce::String& tooltip);
    void add_button(Page page, juce::Button& button, const juce::String& tooltip,
                    std::function<Model::Result(Model&, const Target&)> edit);
    void add_list(Page page, juce::Component& shown, ChoiceBox& list, const juce::String& title,
                  const juce::String& tooltip, const juce::StringArray& items,
                  std::function<void(int)> choose);
    // `set` is told the value, and the drag that it is of.
    void add_cell(Page page, ControlCell& cell, const juce::String& title,
                  const juce::String& tooltip, std::function<void(int, Gesture)> set);
    void done(const Model::Result& result);
    // The scale as the page has it, with one thing changed.
    void change_scale(const std::function<void(engine::Scale&)>& change);
    // One of its amounts, by the drag that it is of.
    void change_groove(int engine::GrooveUse::* amount, int percent, Gesture gesture);
    void ask_grid();
    // Which of the user's own is to go (GRV-8).
    void ask_which_to_remove();
    void show_amount();
    template <typename Change>
    void change_quantizing(Change&& change);

    Model& model_;
    ModulationModel& modulation_;
    Page page_ = Page::clip;
    std::array<juce::TextButton, pages> tabs_;
    std::array<std::vector<juce::Component*>, pages> on_;

    ChoiceBox root_;
    NamedRow root_row_{"Root", root_};
    ChoiceBox scale_;
    NamedRow scale_row_{"Scale", scale_};
    std::array<juce::TextButton, 12> pitches_;
    juce::TextButton fit_{"Fit to scale"};
    juce::TextButton for_new_{"For new clips too"};
    juce::TextButton octave_up_{"Octave up"};
    juce::TextButton octave_down_{"Octave down"};
    juce::TextButton step_up_{"Step up"};
    juce::TextButton step_down_{"Step down"};

    ChoiceBox groove_;
    ControlCell timing_;
    ControlCell groove_velocity_;
    ControlCell first_;
    ControlCell random_;
    juce::TextButton write_{"Write groove"};
    ControlCell amount_;
    juce::Label amount_now_; // while something moves it
    juce::TextButton take_{"From this clip..."};
    juce::TextButton remove_{"Remove one..."};
    std::vector<GroovesModel::Choice> grooves_; // that the list has

    ChoiceBox to_;
    NamedRow to_row_{"To", to_};
    ChoiceBox moves_;
    NamedRow moves_row_{"Moves", moves_};
    ControlCell strength_;
    ControlCell swing_;
    juce::ToggleButton near_{"Leave near ones"};
    juce::TextButton quantize_{"Quantize"};
    ControlCell starts_;
    ControlCell velocities_;
    juce::TextButton humanize_{"Humanize"};
    ControlCell chance_;
    ControlCell repeats_;
    juce::TextButton split_{"Split"};
    juce::TextButton join_{"Join"};
    juce::TextButton legato_{"Legato"};
    juce::TextButton lengths_{"Lengths..."};
    juce::TextButton reverse_{"Reverse"};
    juce::TextButton turn_over_{"Turn over"};
    juce::TextButton twice_{"Twice"};
    juce::TextButton half_{"Half"};
    juce::TextButton switch_off_{"Switch off"};
    juce::TextButton group_{"Group"};
    ControlCell spread_;

    // Of one way to make notes.
    struct Maker {
        const char* name = "";
        ChoiceBox step{};
        std::vector<std::unique_ptr<ControlCell>> cells{};
        juce::Label chords{}; // which steps, of the last one
        juce::TextButton make{};
    };
    std::array<Maker, 3> makers_;
    std::vector<std::function<void()>> follow_; // what refresh() calls
};

} // namespace evenflow::app
