// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tool_window.hpp"

#include <evenflow/app/tuner_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// The tuner (UI-151): how far off the pitch is, to be read from across the room, the pitch
// table as a curve, and one bright button that Space and Return always press.
class TunerPage final : public juce::Component, private juce::Timer {
public:
    // `inputs` are the names of the device's input channels.
    TunerPage(engine::Engine& engine, TunerModel::Links links,
              const std::vector<std::string>& inputs);

    ~TunerPage() override;
    TunerPage(const TunerPage&) = delete;
    TunerPage& operator=(const TunerPage&) = delete;
    TunerPage(TunerPage&&) = delete;
    TunerPage& operator=(TunerPage&&) = delete;

    // Lets go of the outputs.
    void stop();

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    // How far off it is, between 50 cents either way.
    class Needle;
    // What is added at each note.
    class Curve;

    void timerCallback() override;
    void press(TunerModel::Press press);
    void show();
    void close();

    TunerModel model_;
    juce::Label voices_caption_{{}, "Voices"};
    juce::OwnedArray<juce::TextButton> voices_;
    juce::Label input_caption_{{}, "Heard on"};
    juce::ComboBox input_;
    juce::Label progress_;
    juce::Label note_;
    juce::Label large_;
    juce::Label below_;
    std::unique_ptr<Needle> needle_;
    juce::Label heard_;
    juce::Label headline_;
    juce::Label advice_;
    juce::Rectangle<int> trouble_;
    juce::Label text_;
    juce::Label curve_caption_{{}, "What is put right, for each note"};
    std::unique_ptr<Curve> curve_;
    juce::Label from_caption_{{}, "From"};
    juce::TextEditor from_;
    juce::Label to_caption_{{}, "to"};
    juce::TextEditor to_;
    juce::ComboBox step_;
    juce::Label name_caption_{{}, "Name"};
    juce::TextEditor name_;
    std::array<juce::TextButton, 2> others_;
    juce::TextButton bright_;
};

using TunerWindow = ToolWindow<TunerPage>;

} // namespace evenflow::app
