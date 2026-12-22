// SPDX-License-Identifier: AGPL-3.0-or-later

#include "transport_bar.hpp"

#include <evenflow/engine/musical_time.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 30;

juce::String format_position(engine::Tick tick, const engine::Meter& meter)
{
    const auto position = engine::bar_beat_tick(tick, meter);
    return juce::String(position.bar) + "." + juce::String(position.beat) + "."
           + juce::String(position.tick).paddedLeft('0', 5);
}

juce::String format_dropouts(std::uint64_t count)
{
    return "Dropouts " + juce::String(static_cast<juce::int64>(count));
}

juce::String format_cpu_load(double load)
{
    return "CPU " + juce::String(juce::roundToInt(load * 100.0)) + "%";
}

} // namespace

TransportBar::TransportBar(engine::Engine& engine, ProjectSession& session, GridModel& grid)
    : engine_(engine), session_(session), project_(session.project()), grid_(grid),
      transport_(engine.transport()), performance_(engine.performance()),
      tempo_({.min = engine::Tempo::min_hundredths_of_bpm / 100.0,
              .max = engine::Tempo::max_hundredths_of_bpm / 100.0,
              .default_value = engine::Tempo{}.bpm(),
              .unit = "BPM",
              .decimals = 2}),
      numerator_({.min = engine::TimeSignature::min_numerator,
                  .max = engine::TimeSignature::max_numerator,
                  .default_value = static_cast<double>(engine::TimeSignature{}.numerator),
                  .unit = "",
                  .decimals = 0}),
      metronome_volume_({.min = 0.0,
                         .max = 100.0,
                         .default_value = engine::Metronome::default_volume * 100.0,
                         .unit = "%",
                         .decimals = 0})
{
    play_.onClick = [this] { (void)transport_.play(); };
    // Stop while stopped returns to the start (TR-2).
    stop_.onClick = [this] { (void)transport_.stop(); };
    play_.setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkgreen);
    addAndMakeVisible(play_);
    addAndMakeVisible(stop_);
    // Red, so that nobody takes it for Stop.
    stop_all_sound_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff8b1a1a));
    stop_all_sound_.setTooltip("Silences everything at once: clips, notes, effects and plugins");
    stop_all_sound_.onClick = [this] { grid_.stop_all_sound(); };
    addAndMakeVisible(stop_all_sound_);

    position_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 20.0f,
                                        juce::Font::plain));
    position_.setJustificationType(juce::Justification::centred);
    position_.setTooltip("Position: bar.beat.tick");
    position_.setTitle("Position");
    addAndMakeVisible(position_);

    dropouts_.setJustificationType(juce::Justification::centredRight);
    dropouts_.setTooltip("Buffers that missed their deadline");
    dropouts_.setTitle("Dropouts");
    addAndMakeVisible(dropouts_);
    cpu_.setJustificationType(juce::Justification::centredRight);
    cpu_.setTooltip("CPU load: time used over time available per buffer");
    cpu_.setTitle("CPU load");
    addAndMakeVisible(cpu_);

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
    // The Project keeps the tempo, to save it; the Transport plays it.
    tempo_.setValue(project_.tempo().bpm(), juce::dontSendNotification);
    tempo_.onValueChange = [this] {
        // The Project keeps it, the Transport plays it at once; one drag is
        // one undo step.
        session_.set_tempo(engine::Tempo::from_bpm(tempo_.getValue()), tempo_.gesture());
    };
    tempo_.setTitle("Tempo");
    addAndMakeVisible(tempo_);

    // Time signature (TR-5): 1 to 99 over 1, 2, 4, 8 or 16.
    signature_caption_.setText("Signature", juce::dontSendNotification);
    signature_caption_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(signature_caption_);
    numerator_.setSliderStyle(juce::Slider::IncDecButtons);
    numerator_.setIncDecButtonsMode(juce::Slider::incDecButtonsDraggable_Vertical);
    numerator_.setRange(engine::TimeSignature::min_numerator, engine::TimeSignature::max_numerator,
                        1.0);
    numerator_.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 36, 28);
    numerator_.setValue(project_.time_signature().numerator, juce::dontSendNotification);
    numerator_.onValueChange = [this] { change_time_signature(); };
    numerator_.setTitle("Beats in a bar");
    addAndMakeVisible(numerator_);
    over_.setText("/", juce::dontSendNotification);
    over_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(over_);
    for (const int denominator : {1, 2, 4, 8, 16}) {
        denominator_.addItem(juce::String(denominator), denominator);
    }
    denominator_.follow(project_.time_signature().denominator);
    denominator_.on_choice = [this] { change_time_signature(); };
    denominator_.setTitle("Beat length");
    addAndMakeVisible(denominator_);

    // Metronome (TR-7): on or off, and its own volume.
    metronome_.setToggleState(engine_.metronome().enabled(), juce::dontSendNotification);
    metronome_.onClick = [this] { engine_.metronome().set_enabled(metronome_.getToggleState()); };
    addAndMakeVisible(metronome_);
    metronome_volume_.setSliderStyle(juce::Slider::LinearHorizontal);
    metronome_volume_.setRange(0.0, 100.0, 1.0);
    metronome_volume_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 28);
    metronome_volume_.setValue(engine_.metronome().volume() * 100.0, juce::dontSendNotification);
    metronome_volume_.setTooltip("Metronome volume");
    metronome_volume_.onValueChange = [this] {
        engine_.metronome().set_volume(metronome_volume_.getValue() / 100.0);
    };
    metronome_volume_.setTitle("Metronome volume");
    addAndMakeVisible(metronome_volume_);

    // The global launch quantization (TR-10); clips follow it unless given
    // their own (TR-11).
    quantization_caption_.setText("Launch", juce::dontSendNotification);
    quantization_caption_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(quantization_caption_);
    quantizations_ = launch_quantization_choices();
    for (std::size_t i = 0; i < quantizations_.size(); ++i) {
        const std::string name = launch_quantization_name(quantizations_[i]);
        // ComboBox ids start at 1.
        quantization_.addItem(juce::String::fromUTF8(name.c_str()), static_cast<int>(i) + 1);
    }
    quantization_.setTooltip("Global launch quantization");
    quantization_.on_choice = [this] {
        const int id = quantization_.getSelectedId();
        if (id >= 1 && static_cast<std::size_t>(id) <= quantizations_.size()) {
            grid_.set_launch_quantization(quantizations_[static_cast<std::size_t>(id) - 1]);
        }
    };
    quantization_.setTitle("Launch quantization");
    addAndMakeVisible(quantization_);
    next_actions_.setTitle("Next Actions");
    next_actions_.setTooltip("Whether clips do their Next Actions");
    next_actions_.onClick = [this] { grid_.set_next_actions(next_actions_.getToggleState()); };
    addAndMakeVisible(next_actions_);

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
    // All of it fits the window at its default width.
    auto area = getLocalBounds().reduced(8, 6);
    play_.setBounds(area.removeFromLeft(50));
    area.removeFromLeft(6);
    stop_.setBounds(area.removeFromLeft(50));
    area.removeFromLeft(6);
    stop_all_sound_.setBounds(area.removeFromLeft(62));
    position_.setBounds(area.removeFromLeft(114));
    quantization_caption_.setBounds(area.removeFromLeft(48));
    quantization_.setBounds(area.removeFromLeft(112).reduced(0, 4));
    next_actions_.setBounds(area.removeFromLeft(56));
    cpu_.setBounds(area.removeFromRight(72));
    dropouts_.setBounds(area.removeFromRight(88));
    tempo_.setBounds(area.removeFromRight(142));
    tempo_caption_.setBounds(area.removeFromRight(66));
    metronome_volume_.setBounds(area.removeFromRight(80));
    metronome_.setBounds(area.removeFromRight(94));
    denominator_.setBounds(area.removeFromRight(54));
    over_.setBounds(area.removeFromRight(14));
    numerator_.setBounds(area.removeFromRight(86));
    signature_caption_.setBounds(area.removeFromRight(66));
}

void TransportBar::timerCallback()
{
    show_state();
}

void TransportBar::show_state()
{
    const auto state = transport_.state();
    play_.setToggleState(state.playing, juce::dontSendNotification);
    position_.setText(format_position(state.tick, state.meter),
                      juce::dontSendNotification);
    dropouts_.setText(format_dropouts(performance_.dropouts()), juce::dontSendNotification);
    cpu_.setText(format_cpu_load(performance_.cpu_load()), juce::dontSendNotification);

    // An undo or a redo can change the tempo and the time signature under the
    // bar: show the Project's, unless the user is changing them.
    if (engine_.follows_clock() != follows_clock_) {
        follows_clock_ = !follows_clock_;
        tempo_.setEnabled(!follows_clock_);
        tempo_.setTooltip(follows_clock_
                              ? "The tempo of the MIDI input with Sync on. Turn that off in the "
                                "MIDI port settings to set the tempo here."
                              : "");
    }
    // Where the tempo is, it shows that it is not the clock's any more (SYNC-13).
    const bool lost = follows_clock_ && state.clock_lost;
    tempo_caption_.setText(lost             ? "Clock lost"
                           : follows_clock_ ? "Clock"
                                            : "Tempo",
                           juce::dontSendNotification);
    tempo_caption_.setColour(juce::Label::textColourId,
                             lost ? juce::Colours::orange
                                  : getLookAndFeel().findColour(juce::Label::textColourId));
    // The clock's tempo is not the Project's (SYNC-10).
    const double bpm = (follows_clock_ ? state.tempo : project_.tempo()).bpm();
    tempo_.follow(bpm);
    const engine::TimeSignature signature = project_.time_signature();
    numerator_.follow(signature.numerator);
    denominator_.follow(signature.denominator);
    const auto chosen = std::ranges::find(quantizations_, grid_.launch_quantization());
    quantization_.follow(static_cast<int>(chosen - quantizations_.begin()) + 1);
    next_actions_.setToggleState(grid_.next_actions(), juce::dontSendNotification);
}

void TransportBar::change_time_signature()
{
    const engine::TimeSignature signature{.numerator = static_cast<std::int32_t>(numerator_.getValue()),
                                          .denominator = denominator_.getSelectedId()};
    if (!signature.valid() || signature == project_.time_signature()) {
        return;
    }
    try {
        session_.set_time_signature(signature);
    } catch (const std::exception&) {
        // Checked above; nothing may escape into JUCE.
    }
}

} // namespace evenflow::app
