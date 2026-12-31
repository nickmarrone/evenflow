// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "tool_window.hpp"

#include <evenflow/app/export_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace evenflow::app {

// The export window (UI-136): the choices with the files that will come of them and what will
// be missing, then the progress, then what was written. While an export runs, the other
// windows take no input (EXP-12).
class ExportPage final : public juce::Component, private juce::Timer {
public:
    // The model must outlive it.
    explicit ExportPage(ExportModel& model);
    ~ExportPage() override;
    ExportPage(const ExportPage&) = delete;
    ExportPage& operator=(const ExportPage&) = delete;
    ExportPage(ExportPage&&) = delete;
    ExportPage& operator=(ExportPage&&) = delete;

    // Shows the choices, after ExportModel::begin().
    void begin();
    // Not while an export runs: that is cancelled then, and the window stays until it has ended.
    [[nodiscard]] bool may_close();

    void resized() override;
    void paint(juce::Graphics& g) override;

private:
    enum class Stage { choices, running, ended };
    // A file, or in Chosen tracks a track to choose, in the list.
    struct Row final : juce::Component {
        Row();
        void resized() override;
        juce::ToggleButton chosen;
        juce::Label name;
        juce::Label size;
        juce::Label note;
    };

    [[nodiscard]] Stage stage() const;
    void timerCallback() override;
    // Shows what the model has now.
    void refresh();
    void refresh_choices();
    void refresh_progress();
    void refresh_result();
    void show_rows(std::size_t count);
    void show_notes(const juce::StringArray& notes);
    // Has the model take a change of its choices.
    template <typename Change> void change(Change&& make);
    void choose_folder();
    void ask_and_start();
    void start();
    void close();

    ExportModel& model_;

    std::array<juce::Label, 8> captions_; // of the rows of choices
    std::array<juce::TextButton, 3> what_;
    std::array<juce::TextButton, 3> range_;
    ChoiceBox format_;
    ChoiceBox bits_;
    ChoiceBox rate_;
    juce::ToggleButton dither_{"Dither"};
    juce::ToggleButton tail_{"Tail"};
    juce::ToggleButton as_loop_{"As a loop"};
    juce::ToggleButton at_places_{"Files for each place"}; // where there is one in the range
    juce::ToggleButton in_real_time_{"In real time"}; // where hardware is in it (EXP-17)
    juce::TextEditor tail_seconds_;
    juce::Label tail_note_;
    juce::ToggleButton inside_groups_{"Also the tracks inside them"};
    juce::Label folder_;
    juce::TextButton choose_folder_{"Choose..."};

    juce::Label summary_;
    juce::Label percent_;
    juce::Label progress_note_;
    std::optional<double> bar_; // how much of it is full
    juce::Rectangle<int> bar_area_;
    juce::Viewport list_;
    juce::Component rows_;
    std::vector<std::unique_ptr<Row>> row_;
    juce::Label notes_; // what will be missing, or went wrong
    juce::TextButton cancel_{"Cancel"};
    juce::TextButton export_{"Export"};
    juce::TextButton open_folder_{"Open folder"};
    juce::TextButton again_{"Do it again"};
    juce::TextButton close_{"Close"};
    std::unique_ptr<juce::FileChooser> chooser_;
};

using ExportWindow = ToolWindow<ExportPage>;

} // namespace evenflow::app
