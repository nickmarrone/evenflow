// SPDX-License-Identifier: AGPL-3.0-or-later

#include "round_trip_window.hpp"

#include "keyboard_focus.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <utility>

namespace evenflow::app {

namespace {

constexpr int margin = 14;
constexpr int gap = 8;
constexpr int row_height = 28;
constexpr int caption_width = 60;
constexpr int polls_per_second = 20;

} // namespace

RoundTripPage::RoundTripPage(const AudioSettings& settings, std::unique_ptr<RoundTripFlow> flow,
                             std::function<void(double ms)> on_use)
    : flow_(std::move(flow)), on_use_(std::move(on_use))
{
    for (std::size_t n = 0; n < settings.outputs.count(); ++n) {
        if (!settings.outputs.is_cv(n)) {
            output_channels_.push_back(static_cast<std::uint32_t>(n));
            output_.addItem(utf8(settings.outputs.names()[n]),
                            static_cast<int>(output_channels_.size()));
        }
    }
    for (std::size_t n = 0; n < settings.inputs.count(); ++n) {
        input_.addItem(utf8(settings.inputs.names()[n]), static_cast<int>(n) + 1);
    }
    // The last ones are the likeliest to be free.
    output_.setSelectedId(output_.getNumItems(), juce::dontSendNotification);
    input_.setSelectedId(input_.getNumItems(), juce::dontSendNotification);
    output_.setTitle("Out of");
    input_.setTitle("Into");
    heading_.setTitle("Round trip");
    heading_.setFont(parts::font(16.0F, parts::Weight::semi_bold));
    text_.setTitle("About the measurement");
    text_.setJustificationType(juce::Justification::topLeft);
    text_.setMinimumHorizontalScale(1.0F);
    cancel_.onClick = [this] { close(); };
    go_on_.onClick = [this] { go_on(); };
    for (juce::Component* const child : std::initializer_list<juce::Component*>{
             &heading_, &output_caption_, &output_, &input_caption_, &input_, &text_, &cancel_,
             &go_on_}) {
        keep_focus_away(*child);
        addAndMakeVisible(*child);
    }
    show_step();
    setSize(400, 330);
}

void RoundTripPage::stop()
{
    stopTimer();
    flow_->cancel();
}

void RoundTripPage::timerCallback()
{
    if (flow_->poll()) {
        show_step();
    }
}

void RoundTripPage::go_on()
{
    if (flow_->step() == RoundTripFlow::Step::found) {
        on_use_(flow_->correction_ms());
        close();
        return;
    }
    const int output = output_.getSelectedId();
    const int input = input_.getSelectedId();
    if (output < 1 || input < 1) {
        return;
    }
    flow_->begin(output_channels_[static_cast<std::size_t>(output - 1)],
                 static_cast<std::uint32_t>(input - 1));
    startTimerHz(polls_per_second);
    set_refresh_ms(*this, 1000 / polls_per_second);
    show_step();
}

void RoundTripPage::show_step()
{
    using Step = RoundTripFlow::Step;
    const Step step = flow_->step();
    if (step != Step::listening) {
        stopTimer();
    }
    const bool listening = step == Step::listening;
    output_.setEnabled(!listening);
    input_.setEnabled(!listening);
    go_on_.setEnabled(!listening && !output_channels_.empty() && input_.getNumItems() > 0);
    go_on_.setButtonText(step == Step::found    ? "Use this"
                         : step == Step::before ? "Send the sound"
                         : listening            ? "Listening"
                                                : "Try again");
    const auto say = [this](const juce::String& heading, const juce::String& text) {
        heading_.setText(heading, juce::dontSendNotification);
        text_.setText(text, juce::dontSendNotification);
    };
    const juce::String unchanged = "\nNothing was changed.";
    switch (step) {
        case Step::before:
            say("Join the two with a cable.",
                "A short sound at -12 dBFS, three times. It leaves only by this output, so take care "
                "that no loudspeaker is on it.");
            break;
        case Step::listening:
            say("Listening, " + juce::String(flow_->number()) + " of "
                    + juce::String(RoundTripFlow::times),
                {});
            break;
        case Step::found: {
            const double rate = flow_->told().sample_rate;
            const auto frames = [rate](std::int64_t count, bool with_sign) {
                return juce::String(frames_text(count, rate, with_sign));
            };
            say("Found",
                "The device says:  " + frames(flow_->told().device_frames(), false)
                    + "\nMeasured, three times:  " + frames(flow_->measured_frames(), false)
                    + "\nDifference:  " + frames(flow_->difference_frames(), true)
                    + "\n\nUse this for " + juce::String(std::lround(rate)) + " Hz and "
                    + juce::String(static_cast<int>(flow_->told().buffer_frames)) + " frames.");
            break;
        }
        case Step::nothing:
            say("Nothing came back in 2 s",
                "Is the cable in " + output_.getText() + " and " + input_.getText()
                    + "?\nIs the input turned up?" + unchanged);
            break;
        case Step::differs:
            say("It did not come back alike three times",
                "Is there another sound on the input?" + unchanged);
            break;
        case Step::stopped:
            say("It was broken off",
                "Playback was started, or the audio changed." + unchanged);
            break;
        case Step::refused:
            say("It cannot be measured now",
                "Stop playback first, and choose an output and an input that the device has."
                    + unchanged);
            break;
    }
}

void RoundTripPage::close()
{
    if (auto* const window = findParentComponentOfClass<juce::DocumentWindow>()) {
        window->closeButtonPressed();
    }
}

void RoundTripPage::resized()
{
    auto area = getLocalBounds().reduced(margin);
    heading_.setBounds(area.removeFromTop(row_height));
    area.removeFromTop(gap);
    for (const auto& [caption, box] : {std::pair{&output_caption_, &output_},
                                       std::pair{&input_caption_, &input_}}) {
        auto row = area.removeFromTop(row_height);
        caption->setBounds(row.removeFromLeft(caption_width));
        box->setBounds(row);
        area.removeFromTop(gap);
    }
    auto buttons = area.removeFromBottom(row_height);
    cancel_.setBounds(buttons.removeFromLeft(100));
    go_on_.setBounds(buttons.removeFromRight(150));
    area.removeFromBottom(gap);
    text_.setBounds(area);
}

} // namespace evenflow::app
