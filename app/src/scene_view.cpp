// SPDX-License-Identifier: AGPL-3.0-or-later

#include "scene_view.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include <exception>

namespace evenflow::app {

namespace {
constexpr int refreshes_per_second = 30;
constexpr int row_height = 30;
constexpr int caption_width = 140;
} // namespace

SceneView::SceneView(GridModel& grid)
    : grid_(grid),
      tempo_({.min = engine::Tempo::min_hundredths_of_bpm / 100.0,
              .max = engine::Tempo::max_hundredths_of_bpm / 100.0,
              .default_value = engine::Tempo{}.bpm(),
              .unit = "BPM",
              .decimals = 2}),
      numerator_({.min = engine::TimeSignature::min_numerator,
                  .max = engine::TimeSignature::max_numerator,
                  .default_value = static_cast<double>(engine::TimeSignature{}.numerator),
                  .unit = "",
                  .decimals = 0})
{
    setName("Scene");
    setTitle("Scene");
    heading_.setTitle("Scene shown");
    addAndMakeVisible(heading_);

    sets_tempo_.setTitle("Sets the tempo");
    sets_tempo_.setTooltip("Launching the Scene sets the Project's tempo as its clips start");
    sets_tempo_.onClick = [this] {
        if (const auto at = scene()) {
            const auto tempo = sets_tempo_.getToggleState()
                                   ? std::optional(grid_.project_tempo())
                                   : std::nullopt;
            grid_.set_scene_tempo(*at, tempo);
        }
        show_state();
    };
    addAndMakeVisible(sets_tempo_);
    tempo_.setSliderStyle(juce::Slider::IncDecButtons);
    tempo_.setIncDecButtonsMode(juce::Slider::incDecButtonsDraggable_Vertical);
    tempo_.setRange(engine::Tempo::min_hundredths_of_bpm / 100.0,
                    engine::Tempo::max_hundredths_of_bpm / 100.0, 0.01);
    tempo_.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 110, 26);
    tempo_.setTitle("Scene tempo");
    tempo_.onValueChange = [this] {
        if (const auto at = scene()) {
            grid_.set_scene_tempo(*at, engine::Tempo::from_bpm(tempo_.getValue()),
                                  tempo_.gesture());
        }
    };
    addAndMakeVisible(tempo_);
    // GRID-47.
    ignored_.setText("Ignored while the MIDI clock sets the tempo", juce::dontSendNotification);
    ignored_.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
    ignored_.setTitle("Scene tempo ignored");
    addChildComponent(ignored_);

    sets_signature_.setTitle("Sets the time signature");
    sets_signature_.setTooltip(
        "Launching the Scene sets the Project's time signature as its clips start");
    sets_signature_.onClick = [this] {
        if (const auto at = scene()) {
            const auto signature = sets_signature_.getToggleState()
                                       ? std::optional(grid_.project_time_signature())
                                       : std::nullopt;
            grid_.set_scene_time_signature(*at, signature);
        }
        show_state();
    };
    addAndMakeVisible(sets_signature_);
    numerator_.setSliderStyle(juce::Slider::IncDecButtons);
    numerator_.setIncDecButtonsMode(juce::Slider::incDecButtonsDraggable_Vertical);
    numerator_.setRange(engine::TimeSignature::min_numerator, engine::TimeSignature::max_numerator,
                        1.0);
    numerator_.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 36, 26);
    numerator_.setTitle("Scene beats in a bar");
    numerator_.onValueChange = [this] { change_time_signature(numerator_.gesture()); };
    addAndMakeVisible(numerator_);
    over_.setText("/", juce::dontSendNotification);
    over_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(over_);
    for (const int denominator : {1, 2, 4, 8, 16}) {
        denominator_.addItem(juce::String(denominator), denominator);
    }
    denominator_.setTitle("Scene beat length");
    denominator_.on_choice = [this] { change_time_signature({}); };
    addAndMakeVisible(denominator_);

    addAndMakeVisible(next_action_);

    show_state();
    startTimerHz(refreshes_per_second);
}

SceneView::~SceneView()
{
    stopTimer();
}

std::optional<std::size_t> SceneView::scene() const
{
    return grid_.scene_position(shown_);
}

void SceneView::change_time_signature(Gesture gesture)
{
    const engine::TimeSignature signature{
        .numerator = static_cast<std::int32_t>(numerator_.getValue()),
        .denominator = denominator_.getSelectedId()};
    if (const auto at = scene(); at && signature.valid()) {
        grid_.set_scene_time_signature(*at, signature, gesture);
    }
}

void SceneView::timerCallback()
{
    show_state();
}

void SceneView::show_state()
{
    if (const GridModel::Selection selection = grid_.selection();
        selection.kind == GridModel::Selection::Kind::scene) {
        shown_ = grid_.scene_ids().at(selection.scene);
    }
    const std::optional<std::size_t> at = scene();
    heading_.setText(at ? juce::String(juce::CharPointer_UTF8(grid_.scene_label(*at).c_str()))
                        : juce::String("No Scene is selected"),
                     juce::dontSendNotification);
    const auto tempo = at ? grid_.scene_tempo(*at) : std::nullopt;
    const auto signature = at ? grid_.scene_time_signature(*at) : std::nullopt;
    sets_tempo_.setEnabled(at.has_value());
    sets_tempo_.setToggleState(tempo.has_value(), juce::dontSendNotification);
    tempo_.setEnabled(tempo.has_value());
    tempo_.follow(tempo.value_or(grid_.project_tempo()).bpm());
    ignored_.setVisible(tempo.has_value() && grid_.ignores_scene_tempos());
    sets_signature_.setEnabled(at.has_value());
    sets_signature_.setToggleState(signature.has_value(), juce::dontSendNotification);
    numerator_.setEnabled(signature.has_value());
    denominator_.setEnabled(signature.has_value());
    const engine::TimeSignature shown = signature.value_or(grid_.project_time_signature());
    numerator_.follow(shown.numerator);
    denominator_.follow(shown.denominator);
    next_action_.setEnabled(at.has_value());
    next_action_.show(at ? grid_.scene_next_action(*at) : engine::Scene::default_next_action,
                      shown, 4, grid_.next_choices(),
                      [this, id = shown_](const engine::NextAction& action, Gesture gesture) {
                          if (const auto scene = grid_.scene_position(id)) {
                              grid_.set_scene_next_action(*scene, action, gesture);
                          }
                      });
}

void SceneView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
}

void SceneView::resized()
{
    auto area = getLocalBounds().reduced(8, 4);
    heading_.setBounds(area.removeFromTop(row_height));
    auto row = area.removeFromTop(row_height).reduced(0, 2);
    sets_tempo_.setBounds(row.removeFromLeft(caption_width));
    tempo_.setBounds(row.removeFromLeft(160));
    row.removeFromLeft(8);
    ignored_.setBounds(row);
    row = area.removeFromTop(row_height).reduced(0, 2);
    sets_signature_.setBounds(row.removeFromLeft(caption_width));
    numerator_.setBounds(row.removeFromLeft(86));
    over_.setBounds(row.removeFromLeft(14));
    denominator_.setBounds(row.removeFromLeft(60));
    next_action_.setBounds(area.removeFromTop(row_height).reduced(0, 2));
}

} // namespace evenflow::app
