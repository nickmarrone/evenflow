// SPDX-License-Identifier: AGPL-3.0-or-later

#include "preview_controls.hpp"

#include "track_text.hpp"

namespace evenflow::app {

namespace {

constexpr int gap = 4;
constexpr int line = 24;
constexpr int polls_per_second = 30; // what is ready is to be heard soon

} // namespace

PreviewControls::PreviewControls(BrowserPreview& preview)
    : preview_(preview),
      volume_({.min = 0.0,
               .max = 100.0,
               .default_value = engine::SoundPreview::default_volume * 100.0,
               .unit = "%",
               .decimals = 0})
{
    on_.setTooltip("Plays a sound as it is chosen: on the cue output if there is one, else on Main");
    on_.onClick = [this] {
        change([](BrowserPreview::Settings& settings) { settings.on = !settings.on; });
    };
    in_time_.setTooltip("Starts it on the next beat, stretched to the tempo of the Project");
    in_time_.onClick = [this] {
        change([](BrowserPreview::Settings& settings) { settings.in_time = !settings.in_time; });
    };
    addAndMakeVisible(on_);
    addAndMakeVisible(in_time_);
    volume_.setSliderStyle(juce::Slider::LinearHorizontal);
    volume_.setRange(0.0, 100.0, 1.0);
    volume_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 42, line);
    volume_.setTitle("Preview volume");
    volume_.setTooltip("Preview volume");
    volume_.onValueChange = [this] {
        BrowserPreview::Settings settings = preview_.settings();
        settings.volume = volume_.getValue() / 100.0;
        const std::string error = preview_.set(settings);
        if (!error.empty() && on_message) {
            on_message(error);
        }
    };
    addAndMakeVisible(volume_);
    show();
}

void PreviewControls::change(const std::function<void(BrowserPreview::Settings&)>& edit)
{
    BrowserPreview::Settings settings = preview_.settings();
    edit(settings);
    const std::string error = preview_.set(settings);
    if (!error.empty() && on_message) {
        on_message(error);
    }
    show();
    if (settings.on && on_again) {
        on_again();
    }
}

void PreviewControls::show()
{
    const BrowserPreview::Settings& settings = preview_.settings();
    on_.setToggleState(settings.on, juce::dontSendNotification);
    in_time_.setToggleState(settings.in_time, juce::dontSendNotification);
    in_time_.setEnabled(settings.on);
    volume_.setEnabled(settings.on);
    volume_.setValue(settings.volume * 100.0, juce::dontSendNotification);
}

void PreviewControls::visibilityChanged()
{
    if (isVisible()) {
        startTimerHz(polls_per_second);
    } else {
        stopTimer();
    }
}

void PreviewControls::timerCallback()
{
    const std::string problem = preview_.poll();
    if (!problem.empty() && on_message) {
        on_message(problem);
    }
}

void PreviewControls::resized()
{
    auto area = getLocalBounds();
    auto buttons = area.removeFromTop(line);
    on_.setBounds(buttons.removeFromLeft((buttons.getWidth() - gap) / 2));
    buttons.removeFromLeft(gap);
    in_time_.setBounds(buttons);
    area.removeFromTop(gap);
    volume_.setBounds(area.removeFromTop(line));
}

} // namespace evenflow::app
