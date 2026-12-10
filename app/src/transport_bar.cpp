// SPDX-License-Identifier: AGPL-3.0-or-later

#include "transport_bar.hpp"

#include <evenflow/engine/musical_time.hpp>

#include <cstdint>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 30;
// Until the time signature arrives (#12, TR-5), bars are four quarter notes.
constexpr std::int32_t beats_per_bar = 4;

juce::String format_position(engine::Tick tick)
{
    const auto position = engine::bar_beat_tick(tick, beats_per_bar);
    return juce::String(position.bar) + "." + juce::String(position.beat) + "."
           + juce::String(position.tick).paddedLeft('0', 5);
}

} // namespace

TransportBar::TransportBar(engine::Transport& transport)
    : transport_(transport),
      tempo_({.min = engine::Tempo::min_hundredths_of_bpm / 100.0,
              .max = engine::Tempo::max_hundredths_of_bpm / 100.0,
              .default_value = engine::Tempo{}.bpm(),
              .unit = "BPM",
              .decimals = 2})
{
    play_.onClick = [this] { (void)transport_.play(); };
    // Stop while stopped returns to the start (TR-2).
    stop_.onClick = [this] { (void)transport_.stop(); };
    play_.setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkgreen);
    addAndMakeVisible(play_);
    addAndMakeVisible(stop_);

    position_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 20.0f,
                                        juce::Font::plain));
    position_.setJustificationType(juce::Justification::centred);
    position_.setTooltip("Position: bar.beat.tick");
    addAndMakeVisible(position_);

    tempo_caption_.setText("Tempo", juce::dontSendNotification);
    tempo_caption_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(tempo_caption_);

    // 20 to 999 BPM in steps of 0.01 (TR-4): type a value, or drag up and
    // down on the buttons.
    tempo_.setSliderStyle(juce::Slider::IncDecButtons);
    tempo_.setIncDecButtonsMode(juce::Slider::incDecButtonsDraggable_Vertical);
    tempo_.setRange(engine::Tempo::min_hundredths_of_bpm / 100.0,
                    engine::Tempo::max_hundredths_of_bpm / 100.0, 0.01);
    tempo_.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 110, 28);
    tempo_.setValue(transport_.state().tempo.bpm(), juce::dontSendNotification);
    tempo_.onValueChange = [this] {
        transport_.set_tempo(engine::Tempo::from_bpm(tempo_.getValue()));
    };
    addAndMakeVisible(tempo_);

    show_state();
    startTimerHz(refreshes_per_second);
}

TransportBar::~TransportBar()
{
    stopTimer();
}

void TransportBar::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.3f));
}

void TransportBar::resized()
{
    auto area = getLocalBounds().reduced(8, 6);
    play_.setBounds(area.removeFromLeft(70));
    area.removeFromLeft(6);
    stop_.setBounds(area.removeFromLeft(70));
    area.removeFromLeft(16);
    position_.setBounds(area.removeFromLeft(160));
    tempo_.setBounds(area.removeFromRight(170));
    tempo_caption_.setBounds(area.removeFromRight(60));
}

void TransportBar::timerCallback()
{
    show_state();
}

void TransportBar::show_state()
{
    const auto state = transport_.state();
    play_.setToggleState(state.playing, juce::dontSendNotification);
    position_.setText(format_position(state.tick), juce::dontSendNotification);
}

} // namespace evenflow::app
