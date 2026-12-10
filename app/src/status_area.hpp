// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/engine.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// The one status area (UI-22): lists the problems the engine reports, newest
// last, in the strip at the bottom of the window. It polls the engine on a
// timer, so a problem posted from the audio thread appears within a refresh.
// It never opens a dialog; click a message to dismiss it.
//
// The engine must outlive the area.
class StatusArea final : public juce::Component, private juce::Timer {
public:
    explicit StatusArea(engine::Engine& engine);
    ~StatusArea() override;

    StatusArea(const StatusArea&) = delete;
    StatusArea& operator=(const StatusArea&) = delete;
    StatusArea(StatusArea&&) = delete;
    StatusArea& operator=(StatusArea&&) = delete;

    // Problems the UI finds itself, with their reason in words (device trouble).
    void report(const engine::Problem& problem, std::string message);
    void resolve(engine::ProblemKind kind, std::uint32_t subject = 0);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;

private:
    void timerCallback() override;

    static constexpr int row_height = 22;

    engine::Engine& engine_;
    StatusModel model_;
    juce::TextButton test_problem_{"Post test problem"};
};

} // namespace evenflow::app
