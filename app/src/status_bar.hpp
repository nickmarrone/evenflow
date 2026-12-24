// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/engine.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstddef>
#include <functional>

namespace evenflow::app {

// The status bar at the bottom of the window (UI-57): how many problems there are, the
// worst of them and the button that opens their list (UI-58), what the last action said,
// the clock sent, dropouts, CPU load (RT-4), when the Project was saved, what the audio
// runs on, and the settings.
//
// The engine, the session and the model must outlive it.
class StatusBar final : public juce::Component, private juce::Timer {
public:
    StatusBar(engine::Engine& engine, ProjectSession& session, StatusModel& model);
    ~StatusBar() override;

    StatusBar(const StatusBar&) = delete;
    StatusBar& operator=(const StatusBar&) = delete;
    StatusBar(StatusBar&&) = delete;
    StatusBar& operator=(StatusBar&&) = delete;

    std::function<void()> on_problems; // their button was clicked
    std::function<void()> on_settings;

    // What the last action has to say; empty clears it.
    void show_message(const std::string& message);
    // The same, with a button beside it that does what comes next (UI-130), until the next
    // message or for as long as `offered` says so.
    void show_message(const std::string& message, const juce::String& action,
                      std::function<void()> act, std::function<bool()> offered);
    // What the audio runs on.
    void show_audio(const juce::String& audio);

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    // A figure with its name before it.
    class Figure final : public juce::Label {
    public:
        Figure(const juce::String& caption, const juce::String& title, const juce::String& tooltip);
        void show(const juce::String& value);
        [[nodiscard]] int wanted_width() const;
        void paint(juce::Graphics& g) override;

    private:
        juce::String caption_;
    };
    class ProblemsButton final : public juce::Button {
    public:
        ProblemsButton() : juce::Button("Problems") { setTitle("Problems"); }
        void show(std::size_t count);
        [[nodiscard]] int wanted_width() const;

    private:
        [[nodiscard]] juce::String words() const;
        void paintButton(juce::Graphics& g, bool over, bool down) override;
        std::size_t count_ = 0;
    };

    void timerCallback() override;
    void refresh();

    engine::Engine& engine_;
    ProjectSession& session_;
    StatusModel& model_;
    ProblemsButton problems_;
    juce::Label worst_;
    juce::Label message_;
    juce::TextButton action_;
    std::function<bool()> action_offered_;
    Figure disk_{"Disk", "Disk", "How long there is room for what the armed tracks take in"};
    Figure clock_{"Clock out", "Clock out", "The MIDI clock sent to the outputs with Sync on"};
    Figure dropouts_{"Dropouts", "Dropouts", "Buffers that missed their deadline"};
    Figure cpu_{"CPU", "CPU load", "CPU load: time used over time available per buffer"};
    Figure saved_{"Saved", "Saved", "When the Project was last saved"};
    Figure audio_{{}, "Audio", "What the audio runs on"};
    juce::TextButton settings_{"Settings..."};
};

} // namespace evenflow::app
