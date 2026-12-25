// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"
#include "part_keys.hpp"

#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

// The pictures in the Source tab (UI-91).

namespace evenflow::app {

// The output of a Modulator over the last seconds, newest at the right, with a
// mark where it is now (UI-34). It asks for the output itself, faster than
// the view refreshes.
class OutputTrace final : public juce::Component, private juce::Timer {
public:
    explicit OutputTrace(ModulationModel& model);
    ~OutputTrace() override;
    OutputTrace(const OutputTrace&) = delete;
    OutputTrace& operator=(const OutputTrace&) = delete;
    OutputTrace(OutputTrace&&) = delete;
    OutputTrace& operator=(OutputTrace&&) = delete;

    // Starts again for another Modulator; none stops it.
    void follow(std::optional<engine::ModulatorId> modulator, juce::Colour colour);
    void paint(juce::Graphics& g) override;

private:
    void timerCallback() override;

    ModulationModel& model_;
    std::optional<engine::ModulatorId> modulator_;
    juce::Colour colour_;
    std::deque<double> outputs_;
    std::vector<double> voices_; // where each voice is now, of one per voice
};

// A step sequencer's steps, as bars up from the centre line or down from
// it, the one picked lit (SEQ-7). A click picks the step it lands on; a
// stroke draws across them, one undo step to a stroke, and picks the last.
// Each step is a part the window's tests can read.
class StepDisplay final : public juce::Component,
                          public juce::SettableTooltipClient,
                          public PaintsParts,
                          public HasFocusWithin {
public:
    StepDisplay();
    // A step's value is from -100 to +100, as step_control() shows it.
    std::function<void(int step, double value, Gesture gesture)> on_draw;
    std::function<void(int step)> on_pick;

    void show(const engine::StepSequencer& sequencer, int picked);
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;
    // Left and right pick a step, up and down change it by 1 %, with Shift by 10.
    bool keyPressed(const juce::KeyPress& key) override;
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    [[nodiscard]] juce::Rectangle<int> bounds_of(int step) const;
    [[nodiscard]] int step_at(float x) const;
    [[nodiscard]] double value_at(float y) const;
    // Sets each step from the last point of the stroke to this one, so that a
    // fast stroke leaves none out.
    void draw_to(juce::Point<float> at);

    std::array<double, engine::StepSequencer::max_steps> steps_{};
    int count_ = engine::StepSequencer::default_steps;
    int picked_ = 0;
    Gesture gesture_;
    std::optional<juce::Point<float>> last_;
};

// An envelope as its settings make it, with the stages of its mode alone, and where it is now at
// the right (ENV-1, TOOL-67, UI-34).
class EnvelopeShape final : public juce::Component {
public:
    EnvelopeShape();
    void show(const engine::Envelope& envelope, std::optional<double> output, bool on = true);
    void paint(juce::Graphics& g) override;

private:
    engine::Envelope envelope_;
    std::optional<double> output_;
    bool on_ = true;
};

// Two cycles of an LFO as its settings make them, with where it is now at the right (LFO-2,
// UI-34).
class LfoShape final : public juce::Component {
public:
    LfoShape();
    void show(const engine::Modulator& module, std::optional<double> output, bool on);
    void paint(juce::Graphics& g) override;

private:
    engine::Lfo lfo_;
    std::uint64_t seed_ = 0;
    double level_ = 1.0;
    double bias_ = 0.0;
    std::optional<double> output_;
    bool on_ = true;
};

// The waveforms of an LFO side by side, the one it has lit (LFO-2).
class WaveformPicker final : public juce::Component {
public:
    WaveformPicker();
    ~WaveformPicker() override;
    WaveformPicker(const WaveformPicker&) = delete;
    WaveformPicker& operator=(const WaveformPicker&) = delete;
    WaveformPicker(WaveformPicker&&) = delete;
    WaveformPicker& operator=(WaveformPicker&&) = delete;
    std::function<void(engine::LfoWaveform)> on_pick;
    void show(engine::LfoWaveform waveform);
    void resized() override;

private:
    class Choice;
    std::vector<std::unique_ptr<Choice>> choices_;
};

} // namespace evenflow::app
