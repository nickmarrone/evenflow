// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/status_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace evenflow::app {

// The list of problems (UI-58), the worst first, each with what can be done about it
// and a cross to dismiss it. It stands over the lower left of the window once the user
// has asked for it in the status bar, and never opens by itself. It goes with Close or
// Escape, or when nothing is left in it.
//
// The model must outlive it.
class ProblemList final : public juce::Component, private juce::Timer {
public:
    explicit ProblemList(StatusModel& model);
    ~ProblemList() override;

    ProblemList(const ProblemList&) = delete;
    ProblemList& operator=(const ProblemList&) = delete;
    ProblemList(ProblemList&&) = delete;
    ProblemList& operator=(ProblemList&&) = delete;

    static constexpr int widest = 660;

    // Does what a button says; `from` is that button, for a menu to open at. The list
    // itself resets the dropouts.
    std::function<void(StatusModel::Action, const StatusModel::Entry&, juce::Component& from)> on_act;
    // Whether folders are being searched for missing media: the search is then stopped
    // rather than started.
    std::function<bool()> is_searching;
    // It wants another height.
    std::function<void()> on_resize;

    void open();
    void close();
    // The height that shows everything in it.
    [[nodiscard]] int wanted_height() const;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    class Row;

    void timerCallback() override;
    void fill();
    [[nodiscard]] bool searching() const { return is_searching && is_searching(); }

    StatusModel& model_;
    juce::Label heading_;
    juce::TextButton close_{"Close"};
    juce::Component content_;
    juce::Viewport viewport_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::uint64_t shown_revision_ = 0; // of the model
    bool shown_searching_ = false;
    juce::Component::SafePointer<juce::Component> had_focus_;
};

} // namespace evenflow::app
