// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tool_window.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <string>

namespace evenflow::app {

// A report about the app, all of it to be read before any of it is saved (UI-40): the
// one of a crash (UI-39), or one the user asked for. Names of folders, files and tracks
// are in it only once the box is ticked. The user can write down what they were doing and
// what is broken, which is saved with it. Nothing is sent anywhere.
class ReportPage final : public juce::Component {
public:
    // `heading` says what the report is, `report` is as report_text() takes it.
    ReportPage(const juce::String& heading, std::string report);

    void resized() override;

private:
    void show_report();
    void choose_file();
    void save(const juce::File& file);
    void close();

    std::string report_;
    std::string shown_;
    juce::Label heading_;
    juce::Label doing_caption_{{}, "What were you doing?"};
    juce::TextEditor doing_;
    juce::Label broken_caption_{{}, "What is broken?"};
    juce::TextEditor broken_;
    juce::TextEditor text_;
    juce::ToggleButton names_{"Include the names of folders, files and tracks"};
    juce::Label problem_;
    juce::TextButton save_{"Save report..."};
    juce::TextButton close_{"Close"};
    std::unique_ptr<juce::FileChooser> chooser_;
};

using ReportWindow = ToolWindow<ReportPage>;

} // namespace evenflow::app
