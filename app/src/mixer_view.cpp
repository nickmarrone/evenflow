// SPDX-License-Identifier: AGPL-3.0-or-later

#include "mixer_view.hpp"

#include "grid_view.hpp"

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 30;
constexpr int row_height = 26;
constexpr int row_gap = 3;
constexpr int name_height = 20;
constexpr int text_box_width = 64;
constexpr int meter_height = 22;

} // namespace

MixerView::Strip::Strip()
    : volume(MixerModel::volume_control()), pan(MixerModel::pan_control())
{
    volume.setSliderStyle(juce::Slider::LinearHorizontal);
    volume.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    volume.setTooltip("Volume (double-click to reset to 0 dB)");
    pan.setSliderStyle(juce::Slider::LinearHorizontal);
    pan.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    pan.setTooltip("Pan: negative is left, positive is right (double-click to centre)");
    mute.setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkorange);
    mute.setTooltip("Silences this track");
    solo.setColour(juce::TextButton::buttonOnColourId, juce::Colours::goldenrod);
    solo.setTooltip("Plays only this track; Shift-click adds to the tracks soloed");
    name.setJustificationType(juce::Justification::centred);
}

MixerView::MixerView(MixerModel& model) : model_(model)
{
    for (std::size_t track = 0; track < model_.track_count(); ++track) {
        add_strip(track);
    }

    main_ = std::make_unique<Strip>();
    main_->name.setText("Main", juce::dontSendNotification);
    main_->volume.setTooltip("Main volume (double-click to reset to 0 dB)");
    main_->volume.onValueChange = [this] {
        model_.set_main_volume_db(MixerModel::volume_from_control(main_->volume.getValue()));
    };
    main_->meter.on_clear_clip = [this] { model_.reset_main_clip(); };
    addAndMakeVisible(main_->name);
    addAndMakeVisible(main_->meter);
    addAndMakeVisible(main_->volume);

    show_state();
    startTimerHz(refreshes_per_second);
}

MixerView::~MixerView()
{
    stopTimer();
}

void MixerView::add_strip(std::size_t track)
{
    auto strip = std::make_unique<Strip>();
    Strip& s = *strip;
    s.volume.onValueChange = [this, track, &s] {
        model_.set_volume_db(track, MixerModel::volume_from_control(s.volume.getValue()));
    };
    s.pan.onValueChange = [this, track, &s] {
        model_.set_pan(track, MixerModel::pan_from_control(s.pan.getValue()));
    };
    s.mute.onClick = [this, track] { model_.set_mute(track, !model_.strip(track).mute); };
    s.solo.onClick = [this, track] {
        model_.toggle_solo(track, juce::ModifierKeys::currentModifiers.isShiftDown());
        show_state(); // the others' Solo buttons follow at once
    };
    s.meter.on_clear_clip = [this, track] { model_.reset_clip(track); };
    addAndMakeVisible(s.name);
    addAndMakeVisible(s.meter);
    addAndMakeVisible(s.volume);
    addAndMakeVisible(s.pan);
    addAndMakeVisible(s.mute);
    addAndMakeVisible(s.solo);
    strips_.push_back(std::move(strip));
}

void MixerView::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.2f));
    g.setColour(juce::Colours::grey.withAlpha(0.4f));
    const int count = static_cast<int>(strips_.size()) + 1;
    for (int column = 0; column < count; ++column) {
        const int x = GridView::margin + column * (GridView::column_width + GridView::gap);
        g.drawRoundedRectangle(
            juce::Rectangle<float>(static_cast<float>(x), 2.0f,
                                   static_cast<float>(GridView::column_width),
                                   static_cast<float>(getHeight() - 4)),
            3.0f, 1.0f);
    }
}

void MixerView::layout(Strip& strip, int column)
{
    auto area = juce::Rectangle<int>(
                    GridView::margin + column * (GridView::column_width + GridView::gap), 2,
                    GridView::column_width, getHeight() - 4)
                    .reduced(4, 2);
    strip.name.setBounds(area.removeFromTop(name_height));
    strip.meter.setBounds(area.removeFromTop(meter_height));
    area.removeFromTop(row_gap);
    strip.volume.setBounds(area.removeFromTop(row_height));
    area.removeFromTop(row_gap);
    strip.pan.setBounds(area.removeFromTop(row_height));
    area.removeFromTop(row_gap);
    auto buttons = area.removeFromTop(row_height);
    strip.mute.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2 - 2));
    buttons.removeFromLeft(4);
    strip.solo.setBounds(buttons);
}

void MixerView::resized()
{
    for (std::size_t track = 0; track < strips_.size(); ++track) {
        layout(*strips_[track], static_cast<int>(track));
    }
    layout(*main_, static_cast<int>(strips_.size()));
}

void MixerView::timerCallback()
{
    // The meters move by the time that has really passed, whatever the timer's
    // rate turns out to be.
    const double now = juce::Time::getMillisecondCounterHiRes();
    model_.poll_meters(last_poll_ms_ > 0.0 ? (now - last_poll_ms_) / 1000.0
                                           : 1.0 / refreshes_per_second);
    last_poll_ms_ = now;
    show_state();
}

void MixerView::show_state()
{
    for (std::size_t track = 0; track < strips_.size(); ++track) {
        const auto view = model_.strip(track);
        Strip& strip = *strips_[track];
        strip.name.setText(juce::String::fromUTF8(view.name.c_str()), juce::dontSendNotification);
        strip.volume.setValue(MixerModel::control_from_volume(view.volume_db),
                              juce::dontSendNotification);
        strip.pan.setValue(MixerModel::control_from_pan(view.pan), juce::dontSendNotification);
        strip.mute.setToggleState(view.mute, juce::dontSendNotification);
        strip.solo.setToggleState(view.solo, juce::dontSendNotification);
    }
    main_->volume.setValue(MixerModel::control_from_volume(model_.main_volume_db()),
                           juce::dontSendNotification);
    for (std::size_t track = 0; track < strips_.size(); ++track) {
        strips_[track]->meter.show(model_.track_meter(track));
    }
    main_->meter.show(model_.main_meter());
}

} // namespace evenflow::app
