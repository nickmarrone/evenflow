// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "value_slider.hpp"

#include <evenflow/app/browser_preview.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <string>

namespace evenflow::app {

// Under the browser's sounds: whether one is heard as it is chosen, whether in time with the
// Project, and how loud (BRW-8).
class PreviewControls final : public juce::Component, private juce::Timer {
public:
    static constexpr int height = 52;

    explicit PreviewControls(BrowserPreview& preview);

    // The window sets these. It is switched on, or to another time: play what is chosen.
    std::function<void()> on_again;
    std::function<void(const std::string&)> on_message;

    void resized() override;

private:
    void visibilityChanged() override;
    void timerCallback() override;
    void change(const std::function<void(BrowserPreview::Settings&)>& edit);
    void show();

    BrowserPreview& preview_;
    juce::TextButton on_{"Preview"};
    juce::TextButton in_time_{"In time"};
    ValueSlider volume_;
};

} // namespace evenflow::app
