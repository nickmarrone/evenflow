// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tool_window.hpp"
#include "typing.hpp"

#include <evenflow/app/tuning_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// *Tuning* (SCL-3, SCL-6): that of the Project and of each MIDI Track, and which Instruments
// take none.
class TuningPage final : public juce::Component, private juce::Timer {
public:
    explicit TuningPage(TuningModel& model);
    ~TuningPage() override;

    // The user's tunings and the Project may be others.
    void look();
    void resized() override;

private:
    class Row;
    void timerCallback() override;
    void visibilityChanged() override;
    void say(const std::string& what);
    void load(TuningModel::Of of);
    void place_rows();

    TuningModel& model_;
    juce::Label reference_caption_{{}, "Reference"};
    TypingLabel reference_;
    juce::TextButton own_{"Your tunings..."};
    juce::Viewport scroller_;
    juce::Component list_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::vector<std::string> names_;
    juce::Label message_;
    std::unique_ptr<juce::FileChooser> chooser_;
};

using TuningWindow = ToolWindow<TuningPage>;

} // namespace evenflow::app
