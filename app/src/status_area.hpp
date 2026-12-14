// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"

#include <evenflow/app/status_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace evenflow::app {

// The one status area (UI-22): shows the status model's problems, newest last,
// in the strip at the bottom of the window. It only draws them: Upkeep and
// whoever else finds a problem list it in the model. It never opens a dialog;
// click a message to dismiss it. With more messages than it has room for, it
// says which it shows, and the wheel moves through them; a new one is brought into
// sight.
//
// The model must outlive the area.
class StatusArea final : public juce::Component, public PaintsParts, private juce::Timer {
public:
    explicit StatusArea(StatusModel& model);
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
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;
    // The messages.
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;

private:
    void timerCallback() override;

    // A message as it is shown, and where.
    [[nodiscard]] static juce::String text_of(const StatusModel::Entry& entry);
    [[nodiscard]] juce::Rectangle<int> row(std::size_t n) const;
    [[nodiscard]] std::size_t rows() const;
    // The first message shown.
    [[nodiscard]] std::size_t first() const;
    // Which messages are shown, when that is not all: "3 to 4 of 9", and where.
    [[nodiscard]] juce::String place_text() const;
    [[nodiscard]] juce::Rectangle<int> place_bounds() const;

    static constexpr int row_height = 22;

    StatusModel& model_;
    std::uint64_t drawn_revision_ = 0; // of the model
    int newest_seen_ = 0;              // the id of the last message so far
    std::size_t scrolled_ = 0;
};

} // namespace evenflow::app
