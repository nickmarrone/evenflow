// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/engine.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>

namespace evenflow::app {

// The one status area (UI-22): shows the status model's problems, newest last,
// in the strip at the bottom of the window. It only draws them: Upkeep and
// whoever else finds a problem list it in the model. It never opens a dialog;
// click a message to dismiss it.
//
// The engine, which its test button asks for a problem, and the model must
// outlive the area.
class StatusArea final : public juce::Component, private juce::Timer {
public:
    StatusArea(engine::Engine& engine, StatusModel& model);
    ~StatusArea() override;

    StatusArea(const StatusArea&) = delete;
    StatusArea& operator=(const StatusArea&) = delete;
    StatusArea(StatusArea&&) = delete;
    StatusArea& operator=(StatusArea&&) = delete;

    // Clicking a message about missing media (AUD-50) calls this, to offer the
    // link, where any other message is dismissed. The window sets it.
    std::function<void()> on_media_clicked;
    // The same for plugins that crashed (PLG-12), to reload them.
    std::function<void()> on_crash_clicked;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;

private:
    void timerCallback() override;

    static constexpr int row_height = 22;

    engine::Engine& engine_;
    StatusModel& model_;
    std::uint64_t drawn_revision_ = 0; // of the model
    juce::TextButton test_problem_{"Post test problem"};
};

} // namespace evenflow::app
