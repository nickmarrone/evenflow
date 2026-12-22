// SPDX-License-Identifier: AGPL-3.0-or-later

#include "modulation_view.hpp"

#include "preset_menu.hpp"

#include "tap_points.hpp"

#include <evenflow/app/grid_model.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <variant>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 10;
constexpr int row_height = 22;
constexpr int row_gap = 2;
constexpr int title_height = 22;
constexpr int sources_width = 400;
constexpr int text_box_width = 64;
constexpr int curve_box_width = 48;
constexpr int scroll_bar_width = 8;
constexpr int label_width = 52;
constexpr int touched_width = 280;
// The output display: how often it looks, and how much it shows.
constexpr int trace_refreshes_per_second = 30;
constexpr std::size_t trace_length = 4 * trace_refreshes_per_second;

juce::Colour juce_colour(const engine::Colour& colour)
{
    return {colour.red, colour.green, colour.blue};
}

void keep_focus_away(juce::Button& button)
{
    // Space plays and stops the Transport even after a click on these.
    button.setMouseClickGrabsKeyboardFocus(false);
}

} // namespace

ModulationView::OutputTrace::OutputTrace(ModulationModel& model)
    : model_(model)
{
    setTitle("Output");
    setInterceptsMouseClicks(false, false);
}

ModulationView::OutputTrace::~OutputTrace()
{
    stopTimer();
}

void ModulationView::OutputTrace::follow(std::optional<engine::ModulatorId> modulator,
                                         juce::Colour colour)
{
    colour_ = colour;
    if (modulator == modulator_) {
        return;
    }
    modulator_ = modulator;
    outputs_.clear();
    voices_.clear();
    if (modulator_) {
        startTimerHz(trace_refreshes_per_second);
    } else {
        stopTimer();
    }
    repaint();
}

void ModulationView::OutputTrace::timerCallback()
{
    if (!modulator_) {
        return;
    }
    const std::optional<double> output = model_.modulator_output(*modulator_);
    if (!output) {
        return; // not heard yet
    }
    outputs_.push_back(*output);
    while (outputs_.size() > trace_length) {
        outputs_.pop_front();
    }
    voices_ = model_.voice_outputs(*modulator_);
    setDescription(juce::String(*output, 2)
                   + (voices_.empty() ? juce::String{}
                                      : " (" + juce::String(voices_.size())
                                            + (voices_.size() == 1 ? " voice)" : " voices)")));
    repaint();
}

void ModulationView::OutputTrace::paint(juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(juce::Colours::black.withAlpha(0.3f));
    g.fillRoundedRectangle(area, 3.0f);
    g.setColour(juce::Colours::grey.withAlpha(0.4f));
    g.drawHorizontalLine(static_cast<int>(area.getCentreY()), area.getX(), area.getRight());
    if (outputs_.empty()) {
        return;
    }
    // -1 at the bottom, +1 at the top; the newest at the right.
    const auto y_of = [&area](double output) {
        return area.getCentreY()
               - static_cast<float>(std::clamp(output, -1.0, 1.0)) * (area.getHeight() / 2.0f - 2.0f);
    };
    const float step = area.getWidth() / static_cast<float>(trace_length - 1);
    float x = area.getRight() - step * static_cast<float>(outputs_.size() - 1);
    juce::Path path;
    path.startNewSubPath(x, y_of(outputs_.front()));
    for (std::size_t n = 1; n < outputs_.size(); ++n) {
        x += step;
        path.lineTo(x, y_of(outputs_[n]));
    }
    g.setColour(colour_);
    g.strokePath(path, juce::PathStrokeType(1.5f));
    // A mark for each voice, beside that of the one whose line is drawn (UI-34).
    g.setColour(colour_.withAlpha(0.6f));
    for (const double voice : voices_) {
        g.fillEllipse(area.getRight() - 14.0f, y_of(voice) - 2.0f, 4.0f, 4.0f);
    }
    g.setColour(colour_);
    // The mark: where it is now.
    const float now = y_of(outputs_.back());
    g.fillEllipse(area.getRight() - 6.0f, now - 3.0f, 6.0f, 6.0f);
}

ModulationView::StepDisplay::StepDisplay()
{
    setTitle("Steps");
    setTooltip("Steps: drag across them to draw, click one to type its value below");
    setMouseClickGrabsKeyboardFocus(false);
}

void ModulationView::StepDisplay::show(const engine::StepSequencer& sequencer, int picked)
{
    if (sequencer.steps == steps_ && sequencer.count == count_ && picked == picked_) {
        return;
    }
    steps_ = sequencer.steps;
    count_ = sequencer.count;
    picked_ = picked;
    repaint();
}

juce::Rectangle<int> ModulationView::StepDisplay::bounds_of(int step) const
{
    const auto area = getLocalBounds().reduced(1);
    const int left = area.getX() + area.getWidth() * step / count_;
    const int right = area.getX() + area.getWidth() * (step + 1) / count_;
    return {left, area.getY(), right - left, area.getHeight()};
}

int ModulationView::StepDisplay::step_at(float x) const
{
    const auto area = getLocalBounds().reduced(1).toFloat();
    const float place = (x - area.getX()) / std::max(1.0f, area.getWidth());
    return std::clamp(static_cast<int>(std::floor(place * static_cast<float>(count_))), 0,
                      count_ - 1);
}

double ModulationView::StepDisplay::value_at(float y) const
{
    // +100 % at the top, -100 % at the bottom.
    const auto area = getLocalBounds().reduced(1).toFloat();
    const auto up =
        static_cast<double>((area.getCentreY() - y) / std::max(1.0f, area.getHeight() / 2.0f));
    return std::clamp(std::round(up * 100.0), -100.0, 100.0);
}

void ModulationView::StepDisplay::paint(juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(juce::Colours::black.withAlpha(0.3f));
    g.fillRoundedRectangle(area, 3.0f);
    const float centre = area.getCentreY();
    for (int step = 0; step < count_; ++step) {
        const auto cell = bounds_of(step).toFloat().reduced(count_ > 32 ? 0.5f : 1.0f, 2.0f);
        const auto value = static_cast<float>(steps_[static_cast<std::size_t>(step)]);
        const float top = centre - value * cell.getHeight() / 2.0f;
        g.setColour(step == picked_ ? juce::Colours::orange : juce::Colours::darkcyan.brighter(0.4f));
        g.fillRect(juce::Rectangle<float>::leftTopRightBottom(
            cell.getX(), std::min(top, centre), cell.getRight(), std::max(top, centre) + 1.0f));
    }
    g.setColour(juce::Colours::grey.withAlpha(0.6f));
    g.drawHorizontalLine(static_cast<int>(centre), area.getX(), area.getRight());
}

void ModulationView::StepDisplay::mouseDown(const juce::MouseEvent& event)
{
    // A click picks the step; a stroke, once the mouse moves, draws from there.
    gesture_ = Gesture::start();
    last_ = event.position;
    if (on_pick) {
        on_pick(step_at(event.position.x));
    }
}

void ModulationView::StepDisplay::mouseDrag(const juce::MouseEvent& event)
{
    draw_to(event.position);
}

void ModulationView::StepDisplay::mouseUp(const juce::MouseEvent&)
{
    gesture_ = {};
    last_.reset();
}

void ModulationView::StepDisplay::draw_to(juce::Point<float> at)
{
    const juce::Point<float> from = last_.value_or(at);
    last_ = at;
    const int first = step_at(from.x);
    const int last = step_at(at.x);
    const int way = last < first ? -1 : 1;
    for (int step = first;; step += way) {
        // Where the stroke crossed this step, between its two ends.
        const auto cell = bounds_of(step).toFloat();
        const float x = std::clamp(cell.getCentreX(), std::min(from.x, at.x), std::max(from.x, at.x));
        const float across = at.x == from.x ? 1.0f : (x - from.x) / (at.x - from.x);
        const double value = value_at(from.y + (at.y - from.y) * across);
        if (on_draw && steps_[static_cast<std::size_t>(step)] * 100.0 != value) {
            on_draw(step, value, gesture_);
        }
        if (step == last) {
            break;
        }
    }
    if (on_pick) {
        on_pick(last);
    }
}

std::vector<PaintedPart> ModulationView::StepDisplay::painted_parts() const
{
    std::vector<PaintedPart> parts;
    for (int step = 0; step < count_; ++step) {
        const double percent = std::round(steps_[static_cast<std::size_t>(step)] * 100.0);
        parts.push_back({.role = "step",
                         .name = "Step " + juce::String(step + 1),
                         .value = juce::String(static_cast<int>(percent)) + "%",
                         .bounds = bounds_of(step),
                         .selected = step == picked_});
    }
    return parts;
}

ModulationView::SourceRow::SourceRow(const engine::ModulationSource& shown,
                                     const engine::Modulator* modulator)
    : source(shown)
{
    name.setClickingTogglesState(false);
    map.setTooltip("Then click a volume, pan or mute in the mixer, a CV level, a voice's pitch, a "
                   "plugin's parameter, or the strength of any mapping to modulate it");
    keep_focus_away(name);
    keep_focus_away(map);
    if (const auto* voice = std::get_if<engine::VoiceSource>(&source)) {
        switch (voice->output) {
        case engine::VoiceOutput::pitch:
            name.setTooltip("The pitch the voice plays, from five octaves below the reference "
                            "note to five above. Shows its mappings");
            break;
        case engine::VoiceOutput::gate:
            name.setTooltip("Up while the voice plays a note. Shows its mappings");
            break;
        case engine::VoiceOutput::velocity:
            name.setTooltip("The velocity of the voice's last note. Shows its mappings");
            break;
        }
        return;
    }
    if (const auto* note = std::get_if<engine::NoteValueSource>(&source)) {
        switch (note->value) {
        case engine::NoteValue::velocity:
            name.setTooltip("Each note's velocity. Shows its mappings");
            break;
        case engine::NoteValue::pitch:
            name.setTooltip("Each note's pitch, from five octaves below note 60 to five above. "
                            "Shows its mappings");
            break;
        case engine::NoteValue::random:
            name.setTooltip("A random value for each note, drawn when it starts. Shows its "
                            "mappings");
            break;
        }
        return;
    }
    if (std::holds_alternative<engine::MacroId>(source)) {
        name.setTooltip("Shows what this Macro moves");
        value = std::make_unique<ValueSlider>(ModulationModel::macro_control());
        value->setSliderStyle(juce::Slider::LinearHorizontal);
        value->setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
        value->setTooltip("The Macro: moves all that is mapped to it (double-click to reset)");
        value->setScrollWheelEnabled(false); // it scrolls the list
        modulated = std::make_unique<ModulatedControl>();
        modulated->map.setTooltip("Modulates this Macro with the Source picked");
        keep_focus_away(modulated->map);
        remove = std::make_unique<juce::TextButton>("x");
        remove->setTooltip("Removes this Macro and its mappings");
        keep_focus_away(*remove);
        return;
    }
    if (modulator != nullptr && modulator->follower() != nullptr) {
        name.setTooltip("Shows this follower's mappings");
        trigger = std::make_unique<juce::Label>();
        trigger->setTooltip("The sound it follows; pick another in its panel");
        remove = std::make_unique<juce::TextButton>("x");
        remove->setTooltip("Removes this follower and its mappings");
        keep_focus_away(*remove);
        return;
    }
    if (modulator != nullptr
        && (modulator->envelope() != nullptr || modulator->step_sequencer() != nullptr
            || modulator->random() != nullptr)) {
        const juce::String kind = modulator->envelope() != nullptr ? "envelope"
                                  : modulator->random() != nullptr ? "random Modulator"
                                                                   : "step sequencer";
        name.setTooltip("Shows this " + kind + "'s mappings");
        trigger = std::make_unique<juce::Label>();
        trigger->setTooltip("What starts it; pick another in its panel");
        remove = std::make_unique<juce::TextButton>("x");
        remove->setTooltip("Removes this " + kind + " and its mappings");
        keep_focus_away(*remove);
        return;
    }
    const engine::Lfo* const lfo = modulator != nullptr ? modulator->lfo() : nullptr;
    name.setTooltip("Shows this LFO's mappings");
    if (lfo != nullptr && lfo->synced) {
        cycle = std::make_unique<ChoiceBox>();
        for (const auto& word : engine::lfo_cycle_words) {
            cycle->addItem(juce::String(word.word.data(), word.word.size()),
                           cycle->getNumItems() + 1);
        }
        cycle->setTooltip("Rate: how long a cycle takes, in step with the transport");
        cycle->setMouseClickGrabsKeyboardFocus(false);
    } else {
        const ControlSpec control =
            ModulationModel::rate_control(lfo != nullptr && lfo->on_times_ten());
        rate = std::make_unique<ValueSlider>(control);
        rate->setSliderStyle(juce::Slider::LinearHorizontal);
        rate->setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
        rate->setSkewFactorFromMidPoint(2.0 * control.default_value);
        rate->setTooltip("Rate (double-click to reset)");
    }
    remove = std::make_unique<juce::TextButton>("x");
    remove->setTooltip("Removes this LFO and its mappings");
    keep_focus_away(*remove);
}

ModulationView::AmountRow::AmountRow(const ModulationModel::AmountView& amount)
    : id(amount.id), curve(ModulationModel::curve_control())
{
    const auto slider = [](const ControlSpec& control, const char* tooltip) {
        auto made = std::make_unique<ValueSlider>(control);
        made->setSliderStyle(juce::Slider::LinearHorizontal);
        made->setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
        made->setTooltip(tooltip);
        return made;
    };
    if (amount.mode == engine::ModulationMode::offset) {
        strength = slider(ModulationModel::strength_control(),
                          "Strength: how far the Source moves it (double-click to reset)");
        map = std::make_unique<juce::TextButton>("Map");
        map->setTooltip("Modulates this strength with the Source picked");
        map->setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
        keep_focus_away(*map);
        modulated.setJustificationType(juce::Justification::centredRight);
        mode.setButtonText("Offset");
        mode.setTooltip("Adds to what the control says. Click to make it a Range mapping, which "
                        "sets the value instead");
    } else {
        minimum = slider(amount.minimum_control, "Minimum: the value at the Source's lowest");
        maximum = slider(amount.maximum_control,
                         "Maximum: the value at the Source's highest; below the minimum, it "
                         "works upside down");
        mode.setButtonText("Range");
        mode.setTooltip("Sets the value between the two, in place of the control. Click to make "
                        "it an Offset, which adds to what the control says");
    }
    curve.setSliderStyle(juce::Slider::LinearHorizontal);
    curve.setTextBoxStyle(juce::Slider::TextBoxRight, false, curve_box_width, row_height);
    curve.setTooltip("Curve: above 0 the Source gets to its ends sooner, below 0 later "
                     "(double-click to make it straight)");
    polarity.setTooltip("Bipolar moves it both ways from where the control is, unipolar one way");
    remove.setTooltip("Removes this mapping");
    lateness.setColour(juce::Label::textColourId, juce::Colours::orange);
    voices.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    voices.setTooltip("Per voice: each note moves its own. Mono: what it moves has one value for "
                      "all, that of the most recent note, through its release");
    lateness.setTooltip("Its Source's sound comes later than what it moves, so it is this late");
    keep_focus_away(polarity);
    keep_focus_away(mode);
    keep_focus_away(remove);
}

static const char* tooltip(ModulationModel::LfoSetting setting)
{
    using enum ModulationModel::LfoSetting;
    switch (setting) {
    case shape:
        return "Shape: above 0 what the cycle starts with takes longer, below 0 shorter "
               "(double-click to reset)";
    case steps: return "Steps: how many levels the LFO goes through (double-click to turn off)";
    case jitter: return "Jitter: how much of the LFO is random (double-click to turn off)";
    case smooth:
        return "Smooth: turns sudden changes into slopes (double-click to turn off)";
    case level: return "Level: how far the LFO goes, for all its mappings (double-click to reset)";
    case bias: return "Bias: moves the LFO's centre up or down (double-click to reset)";
    case phase: break;
    }
    return "Phase: where in the waveform the cycle starts (double-click to reset)";
}

static const char* tooltip(ModulationModel::EnvelopeSetting setting)
{
    using enum ModulationModel::EnvelopeSetting;
    switch (setting) {
    case delay: return "Delay: how long it waits before it rises (double-click to reset)";
    case attack: return "Attack: how long it takes to rise to its peak (double-click to reset)";
    case hold: return "Hold: how long it stays at its peak (double-click to reset)";
    case decay:
        return "Decay: how long it takes to fall to the sustain level (double-click to reset)";
    case sustain:
        return "Sustain: the level it stays at while it is held (double-click to reset)";
    case release:
        return "Release: how long it takes to fall to 0 once let go (double-click to reset)";
    case attack_curve:
    case decay_curve:
    case release_curve:
        return "Curve: above 0 it goes most of its way early, below 0 late (double-click to "
               "reset)";
    case velocity:
        return "Velocity: how much a note's velocity scales its peak (double-click to turn off)";
    case level:
        return "Level: how far the envelope goes, for all its mappings (double-click to reset)";
    case bias: break;
    }
    return "Bias: moves the envelope up or down (double-click to reset)";
}

static const char* tooltip(ModulationModel::SequencerSetting setting)
{
    using enum ModulationModel::SequencerSetting;
    switch (setting) {
    case rate: return "Rate: steps a second, when it is not synced (double-click to reset)";
    case glide:
        return "Glide: the part of each step spent sliding from the one before (double-click to "
               "turn off)";
    case randomness:
        return "Randomness: how much of each step is a random value, the same each time the "
               "song is played from the start (double-click to turn off)";
    case level:
        return "Level: how far the sequencer goes, for all its mappings (double-click to reset)";
    case bias: break;
    }
    return "Bias: moves the sequencer up or down (double-click to reset)";
}

static const char* tooltip(ModulationModel::RandomSetting setting)
{
    using enum ModulationModel::RandomSetting;
    switch (setting) {
    case rate: return "Rate: new values a second, when it is not synced (double-click to reset)";
    case glide:
        return "Glide: with Hold, the part of each step spent sliding from the value before "
               "(double-click to turn off)";
    case step_size:
        return "Step Size: with Wander, the furthest it goes from one value to the next "
               "(double-click to reset)";
    case level:
        return "Level: how far it goes, for all its mappings (double-click to reset)";
    case bias: break;
    }
    return "Bias: moves it up or down (double-click to reset)";
}

static const char* follower_tooltip(std::size_t setting)
{
    using engine::FollowerSetting;
    switch (setting) {
    case FollowerSetting::gain: return "Gain: raises or lowers the sound before it is measured";
    case FollowerSetting::low_cut_hz:
        return "Low cut: below this the sound is left out, when Cut lows is on";
    case FollowerSetting::high_cut_hz:
        return "High cut: above this the sound is left out, when Cut highs is on";
    case FollowerSetting::rise: return "Rise: how fast it follows the sound getting louder";
    case FollowerSetting::fall: return "Fall: how fast it follows the sound getting quieter";
    case FollowerSetting::floor: return "Floor: the level that gives 0, on the Decibels scale";
    case FollowerSetting::ceiling:
        return "Ceiling: the level that gives the most, on the Decibels scale";
    case FollowerSetting::delay: return "Delay: how long after the sound it moves, when not synced";
    case engine::ModulatorSetting::level:
        return "Level: how far the follower goes, for all its mappings (double-click to reset)";
    default: break;
    }
    return "Bias: moves the follower up or down (double-click to reset)";
}

ModulationView::ModulationView(ModulationModel& model, PresetsModel& presets)
    : model_(model), presets_(presets)
{
    title_.setText("Modulation", juce::dontSendNotification);
    title_.setTitle("Title");
    panel_title_.setTitle("Mappings title");
    touched_.setTitle("Touched parameter");
    waveform_.setTitle("Waveform");
    add_project_lfo_.setTooltip("Adds an LFO to the Project, whichever track is selected");
    add_project_lfo_.onClick = [this] { done(model_.add_lfo(view_.project)); };
    add_track_lfo_.setTooltip("Adds an LFO to the selected track");
    add_track_lfo_.onClick = [this] {
        if (view_.track) {
            done(model_.add_lfo(*view_.track));
        }
    };
    cancel_.setTooltip("Stops mapping");
    cancel_.onClick = [this] {
        model_.cancel_mapping();
        triggerAsyncUpdate();
    };
    touched_.setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
    touched_.onClick = [this] {
        if (view_.touched) {
            const auto [device, parameter] = view_.touched->destination;
            done(model_.click_plugin_parameter(device, parameter));
        }
    };
    add_project_envelope_.setTooltip(
        "Adds an envelope to the Project, whichever track is selected, started by the transport");
    add_project_envelope_.onClick = [this] { done(model_.add_envelope(view_.project)); };
    add_track_envelope_.setTooltip(
        "Adds an envelope to the selected track, started by its notes or its launches");
    add_track_envelope_.onClick = [this] {
        if (view_.track) {
            done(model_.add_envelope(*view_.track));
        }
    };
    add_project_sequencer_.setTooltip(
        "Adds a step sequencer to the Project, whichever track is selected");
    add_project_sequencer_.onClick = [this] { done(model_.add_step_sequencer(view_.project)); };
    add_track_sequencer_.setTooltip("Adds a step sequencer to the selected track");
    add_track_sequencer_.onClick = [this] {
        if (view_.track) {
            done(model_.add_step_sequencer(*view_.track));
        }
    };
    add_project_follower_.setTooltip(
        "Adds a follower to the Project, which follows Main until it is given a track");
    add_project_follower_.onClick = [this] { done(model_.add_follower(view_.project)); };
    add_track_follower_.setTooltip("Adds a follower of the selected track's sound to it");
    add_track_follower_.onClick = [this] {
        if (view_.track) {
            done(model_.add_follower(*view_.track));
        }
    };
    add_project_random_.setTooltip(
        "Adds a random Modulator to the Project, whichever track is selected");
    add_project_random_.onClick = [this] { done(model_.add_random(view_.project)); };
    add_track_random_.setTooltip("Adds a random Modulator to the selected track");
    add_track_random_.onClick = [this] {
        if (view_.track) {
            done(model_.add_random(*view_.track));
        }
    };
    for (auto* button : {&add_project_lfo_, &add_track_lfo_, &add_project_envelope_,
                         &add_track_envelope_, &add_project_sequencer_, &add_track_sequencer_,
                         &add_project_follower_, &add_track_follower_, &add_project_random_,
                         &add_track_random_, &cancel_, &touched_}) {
        keep_focus_away(*button);
    }
    addAndMakeVisible(title_);
    addAndMakeVisible(add_project_lfo_);
    addAndMakeVisible(add_track_lfo_);
    addAndMakeVisible(add_project_envelope_);
    addAndMakeVisible(add_track_envelope_);
    addAndMakeVisible(add_project_sequencer_);
    addAndMakeVisible(add_track_sequencer_);
    addAndMakeVisible(add_project_follower_);
    addAndMakeVisible(add_track_follower_);
    addAndMakeVisible(add_project_random_);
    addAndMakeVisible(add_track_random_);
    addAndMakeVisible(panel_title_);
    addChildComponent(cancel_);
    addChildComponent(touched_);
    for (const auto& word : engine::lfo_waveform_words) {
        waveform_.addItem(ModulationModel::waveform_name(word.value), waveform_.getNumItems() + 1);
    }
    waveform_.setTooltip("Waveform");
    waveform_.setMouseClickGrabsKeyboardFocus(false);
    waveform_.on_choice = [this] {
        const auto index = static_cast<std::size_t>(waveform_.getSelectedItemIndex());
        edit_lfo([&](const auto& lfo) {
            return model_.set_lfo_waveform(lfo.target, lfo.id,
                                           engine::lfo_waveform_words.at(index).value);
        });
    };
    hold_.setTooltip("Freezes the LFO where it is, until this is clicked again");
    hold_.setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkcyan);
    keep_focus_away(hold_);
    hold_.onClick = [this] {
        edit_lfo([&](const auto& lfo) {
            return model_.set_lfo_hold(lfo.target, lfo.id, !lfo.settings().hold);
        });
    };
    retrigger_.setTooltip("Starts the cycle again, at its Phase, of an LFO that is not synced");
    retrigger_.onClick = [this] {
        edit_lfo([&](const auto& lfo) { return model_.retrigger_lfo(lfo.target, lfo.id); });
    };
    sync_.setTooltip("Keeps the LFO in step with the transport, a cycle in a note value or bars");
    sync_.onClick = [this] {
        edit_lfo([&](const auto& lfo) {
            return model_.set_lfo_synced(lfo.target, lfo.id, !lfo.settings().synced);
        });
    };
    times_ten_.setTooltip("Runs an LFO that is not synced ten times as fast, up to 400 Hz");
    times_ten_.onClick = [this] {
        edit_lfo([&](const auto& lfo) {
            return model_.set_lfo_times_ten(lfo.target, lfo.id, !lfo.settings().on_times_ten());
        });
    };
    for (auto* button : {&retrigger_, &sync_, &times_ten_}) {
        button->setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkcyan);
        keep_focus_away(*button);
        lfo_settings_.addAndMakeVisible(*button);
    }
    lfo_settings_.addAndMakeVisible(waveform_);
    lfo_settings_.addAndMakeVisible(hold_);
    for (const auto setting : ModulationModel::lfo_settings) {
        LfoControl& control = *lfo_controls_.emplace_back(std::make_unique<LfoControl>(setting));
        control.label.setText(ModulationModel::lfo_setting_name(setting),
                              juce::dontSendNotification);
        ValueSlider& slider = control.slider;
        slider.setTitle(ModulationModel::lfo_setting_name(setting));
        slider.setSliderStyle(juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, curve_box_width, row_height);
        slider.setTooltip(tooltip(setting));
        slider.onValueChange = [this, setting, &slider] {
            edit_lfo([&](const auto& lfo) {
                return model_.set_lfo(lfo.target, lfo.id, setting, slider.getValue(),
                                      slider.gesture());
            });
        };
        control.modulated.now.setTitle(ModulationModel::lfo_setting_name(setting) + " now");
        control.modulated.now.setJustificationType(juce::Justification::centredRight);
        control.modulated.map.setTitle("Map " + ModulationModel::lfo_setting_name(setting));
        control.modulated.map.setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
        control.modulated.map.setTooltip("Modulates this setting with the Source picked");
        keep_focus_away(control.modulated.map);
        control.modulated.map.onClick = [this, setting] {
            if (const ModulationModel::LfoView* const lfo = selected_lfo()) {
                done(model_.click_lfo_setting(lfo->id, setting));
            }
        };
        lfo_settings_.addAndMakeVisible(control.label);
        lfo_settings_.addAndMakeVisible(slider);
        lfo_settings_.addChildComponent(control.modulated.now);
        lfo_settings_.addChildComponent(control.modulated.map); // over the slider
    }
    lfo_name_.setTitle("LFO name");
    lfo_name_.setTooltip("Its name: click to change it");
    lfo_name_.setEditable(true, false, false);
    lfo_name_.onTextChange = [this] {
        const std::string name = lfo_name_.getText().toStdString();
        edit_modulator([&](const auto& selected) {
            return model_.rename_modulator(selected.target, selected.id, name);
        });
    };
    on_.setTooltip("Off, its mappings fade away and a Range mapping leaves its control's value");
    on_.onClick = [this] {
        edit_modulator([&](const auto& selected) {
            return model_.set_modulator_on(selected.target, selected.id, !selected.modulator->on);
        });
    };
    colour_.setTooltip("Its colour");
    colour_.onClick = [this] { show_colour_menu(); };
    duplicate_.setTooltip("Adds a copy after it, with its mappings or without");
    duplicate_.onClick = [this] { show_duplicate_menu(); };
    move_.setTooltip("Moves it, with its mappings, to the Project, Main or another track");
    move_.onClick = [this] { show_move_menu(); };
    presets_button_.setTooltip("Loads a preset, and saves the settings as one or as the default");
    presets_button_.onClick = [this] {
        if (const auto selected = selected_modulator()) {
            show_presets(presets_button_, *this, presets_, presets_.of(selected->id),
                         [this](const std::string& message) { done(message); });
        }
    };
    for (auto* button : {&on_, &colour_, &duplicate_, &move_, &presets_button_}) {
        button->setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkcyan);
        keep_focus_away(*button);
        modulator_header_.addAndMakeVisible(*button);
    }
    modulator_header_.addAndMakeVisible(lfo_name_);
    modulator_header_.addAndMakeVisible(trace_);
    addChildComponent(modulator_header_);
    macro_name_.setTitle("Macro name");
    macro_name_.setTooltip("Its name: click to change it. Empty, it is that of its first mapping");
    macro_name_.setEditable(true, false, false);
    macro_name_.onTextChange = [this] {
        if (const ModulationModel::MacroView* const macro = selected_macro()) {
            done(model_.rename_macro(macro->id, macro_name_.getText().toStdString()));
        }
    };
    macro_colour_.setTitle("Macro colour");
    macro_colour_.setTooltip("Its colour");
    macro_colour_.onClick = [this] { show_macro_colour_menu(); };
    macro_default_.setTooltip("Makes the value it has now the one a double-click resets it to");
    macro_default_.onClick = [this] {
        if (const ModulationModel::MacroView* const macro = selected_macro()) {
            done(model_.set_macro_default(macro->id));
        }
    };
    macro_header_.addAndMakeVisible(macro_name_);
    for (auto* button : {&macro_colour_, &macro_default_}) {
        keep_focus_away(*button);
        macro_header_.addAndMakeVisible(*button);
    }
    addChildComponent(macro_header_);
    setWantsKeyboardFocus(true);
    addChildComponent(lfo_settings_);
    make_envelope_settings();
    addChildComponent(envelope_settings_);
    make_sequencer_settings();
    addChildComponent(sequencer_settings_);
    make_random_settings();
    addChildComponent(random_settings_);
    make_follower_settings();
    addChildComponent(follower_settings_);
    for (auto [view, list] : {std::pair{&source_view_, &source_list_},
                              std::pair{&amount_view_, &amount_list_}}) {
        view->setViewedComponent(list, false);
        view->setScrollBarsShown(true, false);
        view->setScrollBarThickness(scroll_bar_width);
        addAndMakeVisible(view);
    }
    refresh();
    startTimerHz(refreshes_per_second);
}

void ModulationView::make_envelope_settings()
{
    mode_.setTitle("Mode");
    for (const auto& word : engine::envelope_mode_words) {
        mode_.addItem(ModulationModel::mode_name(word.value), mode_.getNumItems() + 1);
    }
    mode_.setTooltip("Mode: Held waits at the sustain level until it is let go, Once goes "
                     "through every other stage, Loop repeats its attack, hold and decay");
    mode_.setMouseClickGrabsKeyboardFocus(false);
    mode_.on_choice = [this] {
        const auto index = static_cast<std::size_t>(mode_.getSelectedItemIndex());
        edit_envelope([&](const auto& envelope) {
            return model_.set_envelope_mode(envelope.target, envelope.id,
                                            engine::envelope_mode_words.at(index).value);
        });
    };
    trigger_.setTitle("Trigger");
    trigger_.setTooltip("Trigger: what starts it, and holds it until it lets go");
    trigger_.setMouseClickGrabsKeyboardFocus(false);
    trigger_.on_choice = [this] {
        const int index = trigger_.getSelectedItemIndex();
        edit_envelope([&](const auto& envelope) {
            if (index < 0 || static_cast<std::size_t>(index) >= envelope.triggers.size()) {
                return std::string{};
            }
            return model_.set_trigger(envelope.target, envelope.id,
                                      envelope.triggers[static_cast<std::size_t>(index)].trigger);
        });
    };
    press_.setTooltip("Starts the envelope, and holds it until this is let go, whatever its "
                      "trigger");
    make_press_button(press_);
    from_zero_.setTooltip("Started again, it rises from 0 rather than from where it is");
    from_zero_.onClick = [this] {
        edit_envelope([&](const auto& envelope) {
            return model_.set_envelope_from_zero(envelope.target, envelope.id,
                                                 !envelope.settings().from_zero);
        });
    };
    legato_.setTooltip("Notes that overlap start it once, with the first, and let it go with "
                       "the last");
    legato_.onClick = [this] {
        edit_envelope([&](const auto& envelope) {
            return model_.set_envelope_legato(envelope.target, envelope.id,
                                              !envelope.settings().legato);
        });
    };
    per_voice_.setTooltip("A copy for each note, which starts with it, rather than one for all");
    per_voice_.onClick = [this] {
        edit_modulator([&](const auto& modulator) {
            return model_.set_per_voice(modulator.target, modulator.id, !view_.per_voice);
        });
    };
    for (auto* button : {&press_, &from_zero_, &legato_, &per_voice_}) {
        button->setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkcyan);
        keep_focus_away(*button);
    }
    envelope_settings_.addAndMakeVisible(press_);
    // Beside its name: there is room there.
    modulator_header_.addChildComponent(from_zero_);
    modulator_header_.addChildComponent(legato_);
    modulator_header_.addChildComponent(per_voice_);
    envelope_settings_.addAndMakeVisible(mode_);
    envelope_settings_.addAndMakeVisible(trigger_);
    for (const auto setting : ModulationModel::envelope_settings) {
        EnvelopeControl& control =
            *envelope_controls_.emplace_back(std::make_unique<EnvelopeControl>(setting));
        const juce::String name = ModulationModel::envelope_setting_name(setting);
        control.label.setText(name, juce::dontSendNotification);
        ValueSlider& slider = control.slider;
        slider.setTitle(name);
        slider.setSliderStyle(juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
        slider.setTooltip(tooltip(setting));
        slider.onValueChange = [this, setting, &slider] {
            edit_envelope([&](const auto& envelope) {
                return model_.set_envelope(envelope.target, envelope.id, setting,
                                           slider.getValue(), slider.gesture());
            });
        };
        control.modulated.now.setTitle(name + " now");
        control.modulated.now.setJustificationType(juce::Justification::centredRight);
        control.modulated.map.setTitle("Map " + name);
        control.modulated.map.setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
        control.modulated.map.setTooltip("Modulates this setting with the Source picked");
        keep_focus_away(control.modulated.map);
        control.modulated.map.onClick = [this, setting] {
            if (const ModulationModel::EnvelopeView* const envelope = selected_envelope()) {
                done(model_.click_envelope_setting(envelope->id, setting));
            }
        };
        envelope_settings_.addAndMakeVisible(control.label);
        envelope_settings_.addAndMakeVisible(slider);
        envelope_settings_.addChildComponent(control.modulated.now);
        envelope_settings_.addChildComponent(control.modulated.map); // over the slider
    }
}

void ModulationView::make_press_button(juce::TextButton& button)
{
    // Held while the mouse holds it; a click from the keyboard or a screen reader
    // is a press let go at once.
    button.onStateChange = [this, &button] {
        const bool down = button.isDown();
        if (down && !pressed_) {
            if (const auto selected = selected_modulator()) {
                pressed_ = std::pair{selected->target, selected->id};
                done(model_.press(selected->target, selected->id, true));
            }
        } else if (!down && pressed_) {
            const auto [target, id] = *pressed_;
            pressed_.reset();
            let_go_ = true;
            done(model_.press(target, id, false));
        }
    };
    button.onClick = [this] {
        if (std::exchange(let_go_, false)) {
            return;
        }
        edit_modulator([&](const auto& selected) {
            std::string said = model_.press(selected.target, selected.id, true);
            return said.empty() ? model_.press(selected.target, selected.id, false) : said;
        });
    };
}

void ModulationView::make_sequencer_settings()
{
    step_display_.on_pick = [this](int step) {
        if (const ModulationModel::SequencerView* const sequencer = selected_sequencer()) {
            picked_steps_[sequencer->id] = step;
            show_values();
        }
    };
    step_display_.on_draw = [this](int step, double value, Gesture gesture) {
        edit_sequencer([&](const auto& sequencer) {
            return model_.set_step(sequencer.target, sequencer.id, step, value, gesture);
        });
    };
    step_label_.setTitle("Step");
    step_value_.setTitle("Step value");
    step_value_.setSliderStyle(juce::Slider::LinearHorizontal);
    step_value_.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    step_value_.setTooltip("The value of the step picked on the display (double-click to reset)");
    step_value_.onValueChange = [this] {
        edit_sequencer([&](const auto& sequencer) {
            const int step = picked_steps_[sequencer.id];
            return model_.set_step(sequencer.target, sequencer.id, step, step_value_.getValue(),
                                   step_value_.gesture());
        });
    };
    shift_left_.setTitle("Shift steps left");
    shift_left_.setTooltip("Moves every step one place earlier, the first coming round to the end");
    shift_left_.onClick = [this] {
        edit_sequencer([&](const auto& sequencer) {
            return model_.shift_steps(sequencer.target, sequencer.id, -1);
        });
    };
    shift_right_.setTitle("Shift steps right");
    shift_right_.setTooltip("Moves every step one place later, the last coming round to the start");
    shift_right_.onClick = [this] {
        edit_sequencer([&](const auto& sequencer) {
            return model_.shift_steps(sequencer.target, sequencer.id, 1);
        });
    };
    count_label_.setText("Count", juce::dontSendNotification);
    step_count_.setTitle("Step count");
    step_count_.setSliderStyle(juce::Slider::LinearHorizontal);
    step_count_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 32, row_height);
    step_count_.setTooltip("How many steps it plays; those a shorter list leaves out come back "
                           "with a longer one until the Project is closed (double-click to reset)");
    step_count_.onValueChange = [this] {
        edit_sequencer([&](const auto& sequencer) {
            return model_.set_step_count(sequencer.target, sequencer.id,
                                         static_cast<int>(std::lround(step_count_.getValue())));
        });
    };
    direction_.setTitle("Direction");
    for (const auto& word : engine::step_direction_words) {
        direction_.addItem(ModulationModel::direction_name(word.value),
                           direction_.getNumItems() + 1);
    }
    direction_.setTooltip("Direction: the order it plays its steps in");
    direction_.setMouseClickGrabsKeyboardFocus(false);
    direction_.on_choice = [this] {
        const auto index = static_cast<std::size_t>(direction_.getSelectedItemIndex());
        edit_sequencer([&](const auto& sequencer) {
            return model_.set_sequencer_direction(sequencer.target, sequencer.id,
                                                  engine::step_direction_words.at(index).value);
        });
    };
    length_.setTitle("Length");
    for (const auto& word : engine::lfo_cycle_words) {
        length_.addItem(juce::String(word.word.data(), word.word.size()), length_.getNumItems() + 1);
    }
    length_.setTooltip("Rate: how long a step lasts, in step with the transport");
    length_.setMouseClickGrabsKeyboardFocus(false);
    length_.on_choice = [this] {
        const auto index = static_cast<std::size_t>(length_.getSelectedItemIndex());
        edit_sequencer([&](const auto& sequencer) {
            return model_.set_sequencer_length(sequencer.target, sequencer.id,
                                               engine::lfo_cycle_words.at(index).value);
        });
    };
    sequencer_sync_.setTooltip("Keeps the steps in step with the transport, each a note value or "
                               "bars long");
    sequencer_sync_.onClick = [this] {
        edit_sequencer([&](const auto& sequencer) {
            return model_.set_sequencer_synced(sequencer.target, sequencer.id,
                                               !sequencer.settings().synced);
        });
    };
    sequencer_trigger_.setTitle("Trigger");
    sequencer_trigger_.setTooltip("Trigger: what starts it from its first step, when it is not "
                                  "synced");
    sequencer_trigger_.setMouseClickGrabsKeyboardFocus(false);
    sequencer_trigger_.on_choice = [this] {
        const int index = sequencer_trigger_.getSelectedItemIndex();
        edit_sequencer([&](const auto& sequencer) {
            if (index < 0 || static_cast<std::size_t>(index) >= sequencer.triggers.size()) {
                return std::string{};
            }
            return model_.set_trigger(sequencer.target, sequencer.id,
                                      sequencer.triggers[static_cast<std::size_t>(index)].trigger);
        });
    };
    sequencer_press_.setTooltip("Starts it from its first step, when it is not synced");
    make_press_button(sequencer_press_);
    for (auto* button : {&shift_left_, &shift_right_, &sequencer_sync_, &sequencer_press_}) {
        button->setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkcyan);
        keep_focus_away(*button);
        sequencer_settings_.addAndMakeVisible(*button);
    }
    for (juce::Component* part :
         std::initializer_list<juce::Component*>{&step_display_, &step_label_, &step_value_,
                                                 &count_label_, &step_count_, &direction_,
                                                 &sequencer_trigger_}) {
        sequencer_settings_.addAndMakeVisible(part);
    }
    sequencer_settings_.addChildComponent(length_);
    for (const auto setting : ModulationModel::sequencer_settings) {
        SequencerControl& control =
            *sequencer_controls_.emplace_back(std::make_unique<SequencerControl>(setting));
        const juce::String name = ModulationModel::sequencer_setting_name(setting);
        control.label.setText(name, juce::dontSendNotification);
        ValueSlider& slider = control.slider;
        slider.setTitle(name);
        slider.setSliderStyle(juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
        slider.setTooltip(tooltip(setting));
        slider.onValueChange = [this, setting, &slider] {
            edit_sequencer([&](const auto& sequencer) {
                return model_.set_sequencer(sequencer.target, sequencer.id, setting,
                                            slider.getValue(), slider.gesture());
            });
        };
        control.modulated.now.setTitle(name + " now");
        control.modulated.now.setJustificationType(juce::Justification::centredRight);
        control.modulated.map.setTitle("Map " + name);
        control.modulated.map.setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
        control.modulated.map.setTooltip("Modulates this setting with the Source picked");
        keep_focus_away(control.modulated.map);
        control.modulated.map.onClick = [this, setting] {
            if (const ModulationModel::SequencerView* const sequencer = selected_sequencer()) {
                done(model_.click_sequencer_setting(sequencer->id, setting));
            }
        };
        sequencer_settings_.addAndMakeVisible(control.label);
        sequencer_settings_.addAndMakeVisible(slider);
        sequencer_settings_.addChildComponent(control.modulated.now);
        sequencer_settings_.addChildComponent(control.modulated.map); // over the slider
    }
}

void ModulationView::make_random_settings()
{
    character_.setTitle("Character");
    for (const auto& word : engine::random_character_words) {
        character_.addItem(ModulationModel::character_name(word.value),
                           character_.getNumItems() + 1);
    }
    character_.setTooltip("Character: how it moves. Drift is slow and smooth, Wander stays near "
                          "where it was, Turbulence has fast motion on top, and Hold jumps");
    character_.on_choice = [this] {
        const auto index = static_cast<std::size_t>(character_.getSelectedItemIndex());
        edit_random([&](const auto& random) {
            return model_.set_random_character(random.target, random.id,
                                               engine::random_character_words.at(index).value);
        });
    };
    random_length_.setTitle("Length");
    for (const auto& word : engine::lfo_cycle_words) {
        random_length_.addItem(juce::String(word.word.data(), word.word.size()),
                               random_length_.getNumItems() + 1);
    }
    random_length_.setTooltip("Rate: how long it takes to a new value, in step with the transport");
    random_length_.on_choice = [this] {
        const auto index = static_cast<std::size_t>(random_length_.getSelectedItemIndex());
        edit_random([&](const auto& random) {
            return model_.set_random_length(random.target, random.id,
                                            engine::lfo_cycle_words.at(index).value);
        });
    };
    random_sync_.setTooltip("Keeps it in step with the transport, a new value each note value or "
                            "some bars");
    random_sync_.onClick = [this] {
        edit_random([&](const auto& random) {
            return model_.set_random_synced(random.target, random.id, !random.settings().synced);
        });
    };
    random_trigger_.setTitle("Trigger");
    random_trigger_.setTooltip("Trigger: what starts its sequence again, when it is not synced");
    random_trigger_.on_choice = [this] {
        const int index = random_trigger_.getSelectedItemIndex();
        edit_random([&](const auto& random) {
            if (index < 0 || static_cast<std::size_t>(index) >= random.triggers.size()) {
                return std::string{};
            }
            return model_.set_trigger(random.target, random.id,
                                      random.triggers[static_cast<std::size_t>(index)].trigger);
        });
    };
    random_press_.setTooltip("Starts its sequence again, when it is not synced");
    make_press_button(random_press_);
    reseed_.setTooltip("Gives it a new random sequence, with the settings as they are; undo "
                       "brings the old one back");
    reseed_.onClick = [this] {
        edit_random([&](const auto& random) { return model_.reseed(random.target, random.id); });
    };
    for (auto* button : {&random_sync_, &random_press_, &reseed_}) {
        button->setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkcyan);
        keep_focus_away(*button);
        random_settings_.addAndMakeVisible(*button);
    }
    for (ChoiceBox* const box : {&character_, &random_trigger_}) {
        box->setMouseClickGrabsKeyboardFocus(false);
        random_settings_.addAndMakeVisible(*box);
    }
    random_length_.setMouseClickGrabsKeyboardFocus(false);
    random_settings_.addChildComponent(random_length_);
    for (const auto setting : ModulationModel::random_settings) {
        RandomControl& control =
            *random_controls_.emplace_back(std::make_unique<RandomControl>(setting));
        const juce::String name = ModulationModel::random_setting_name(setting);
        control.label.setText(name, juce::dontSendNotification);
        ValueSlider& slider = control.slider;
        slider.setTitle(name);
        slider.setSliderStyle(juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
        slider.setTooltip(tooltip(setting));
        slider.onValueChange = [this, setting, &slider] {
            edit_random([&](const auto& random) {
                return model_.set_random(random.target, random.id, setting,
                                            slider.getValue(), slider.gesture());
            });
        };
        control.modulated.now.setTitle(name + " now");
        control.modulated.now.setJustificationType(juce::Justification::centredRight);
        control.modulated.map.setTitle("Map " + name);
        control.modulated.map.setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
        control.modulated.map.setTooltip("Modulates this setting with the Source picked");
        keep_focus_away(control.modulated.map);
        control.modulated.map.onClick = [this, setting] {
            if (const ModulationModel::RandomView* const random = selected_random()) {
                done(model_.click_random_setting(random->id, setting));
            }
        };
        random_settings_.addAndMakeVisible(control.label);
        random_settings_.addAndMakeVisible(slider);
        random_settings_.addChildComponent(control.modulated.now);
        random_settings_.addChildComponent(control.modulated.map); // over the slider
    }
}

void ModulationView::make_follower_settings()
{
    follower_source_.setTitle("Follows");
    follower_source_.setTooltip("Follows: the track whose sound it measures, or Main");
    follower_source_.setMouseClickGrabsKeyboardFocus(false);
    follower_source_.on_choice = [this] {
        const int index = follower_source_.getSelectedItemIndex();
        edit_follower([&](const auto& follower) {
            if (index < 0 || static_cast<std::size_t>(index) >= follower_sources_.size()) {
                return std::string{};
            }
            return model_.set_follower_source(follower.target, follower.id,
                                              follower_sources_[static_cast<std::size_t>(index)]);
        });
    };
    follower_tap_.setTitle("Tap point");
    follower_tap_.addItemList(tap_names(), 1);
    follower_tap_.setTooltip("Tap point: where on that track it listens");
    follower_tap_.setMouseClickGrabsKeyboardFocus(false);
    follower_tap_.on_choice = [this] {
        const int item = follower_tap_.getSelectedId();
        edit_follower([&](const auto& follower) {
            return model_.set_follower_tap(follower.target, follower.id, tap_of(item));
        });
    };
    const auto list = [this](ChoiceBox& box, std::size_t setting, const char* tip) {
        box.setTitle(ModulationModel::follower_setting_name(setting));
        for (const std::string& name : ModulationModel::follower_choices(setting)) {
            box.addItem(juce::String::fromUTF8(name.c_str()), box.getNumItems() + 1);
        }
        box.setTooltip(tip);
        box.setMouseClickGrabsKeyboardFocus(false);
        box.on_choice = [this, &box, setting] {
            const int index = box.getSelectedItemIndex();
            edit_follower([&](const auto& follower) {
                return model_.set_follower(follower.target, follower.id, setting, index);
            });
        };
    };
    list(follower_detect_, engine::FollowerSetting::detect,
         "Detect: Peak follows the sound's peaks, RMS its average power");
    list(follower_scale_, engine::FollowerSetting::scale,
         "Scale: Linear gives the level as it is, Decibels from the floor to the ceiling");
    list(follower_delay_note_, engine::FollowerSetting::delay_note,
         "Delay: how long after the sound it moves, in step with the transport");
    const auto toggle = [this](juce::TextButton& button, std::size_t setting, const char* tip) {
        button.setTooltip(tip);
        button.onClick = [this, &button, setting] {
            edit_follower([&](const auto& follower) {
                return model_.set_follower(follower.target, follower.id, setting,
                                           button.getToggleState() ? 0.0 : 1.0);
            });
        };
        button.setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkcyan);
        keep_focus_away(button);
        follower_settings_.addAndMakeVisible(button);
    };
    toggle(follower_low_cut_, engine::FollowerSetting::low_cut,
           "Leaves out the sound below the low cut");
    toggle(follower_high_cut_, engine::FollowerSetting::high_cut,
           "Leaves out the sound above the high cut");
    toggle(follower_sync_, engine::FollowerSetting::delay_synced,
           "Keeps the delay in step with the transport, a note value long");
    for (juce::Component* part : std::initializer_list<juce::Component*>{
             &follower_source_, &follower_tap_, &follower_detect_, &follower_scale_}) {
        follower_settings_.addAndMakeVisible(part);
    }
    follower_settings_.addChildComponent(follower_delay_note_);
    for (const std::size_t setting : ModulationModel::follower_controls) {
        FollowerControl& control =
            *follower_controls_.emplace_back(std::make_unique<FollowerControl>(setting));
        const juce::String name = ModulationModel::follower_setting_name(setting);
        // The frequencies' names are too long for their place.
        control.label.setText(setting == engine::FollowerSetting::low_cut_hz    ? "Low cut"
                              : setting == engine::FollowerSetting::high_cut_hz ? "High cut"
                                                                                : name,
                              juce::dontSendNotification);
        ValueSlider& slider = control.slider;
        slider.setTitle(name);
        slider.setSliderStyle(juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
        slider.setTooltip(follower_tooltip(setting));
        slider.onValueChange = [this, setting, &slider] {
            edit_follower([&](const auto& follower) {
                return model_.set_follower(follower.target, follower.id, setting,
                                           slider.getValue(), slider.gesture());
            });
        };
        control.modulated.now.setTitle(name + " now");
        control.modulated.now.setJustificationType(juce::Justification::centredRight);
        control.modulated.map.setTitle("Map " + name);
        control.modulated.map.setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
        control.modulated.map.setTooltip("Modulates this setting with the Source picked");
        keep_focus_away(control.modulated.map);
        control.modulated.map.onClick = [this, setting] {
            if (const ModulationModel::FollowerView* const follower = selected_follower()) {
                done(model_.click_follower_setting(follower->id, setting));
            }
        };
        follower_settings_.addAndMakeVisible(control.label);
        follower_settings_.addAndMakeVisible(slider);
        follower_settings_.addChildComponent(control.modulated.now);
        follower_settings_.addChildComponent(control.modulated.map); // over the slider
    }
}

ModulationView::~ModulationView()
{
    stopTimer();
    cancelPendingUpdate();
}

void ModulationView::timerCallback()
{
    refresh();
}

void ModulationView::handleAsyncUpdate()
{
    refresh();
}

void ModulationView::done(std::string message)
{
    message_ = std::move(message);
    resized(); // the lists make room for it
    repaint();
    // The rows follow once the click that made the edit is over: an edit can
    // remove the row the click was on.
    triggerAsyncUpdate();
}

void ModulationView::refresh()
{
    ModulationModel::View view = model_.view();
    if ((view.project != view_.project || view.track != view_.track) && !message_.empty()) {
        message_.clear(); // what was said was about another track
        resized();
        repaint();
    }
    view_ = std::move(view);
    std::string structure = std::to_string(view_.project.project);
    for (const auto& lfo : view_.lfos) {
        structure += ",l" + std::to_string(static_cast<std::uint64_t>(lfo.id));
        // Each has another control for the rate.
        structure += lfo.settings().synced ? "s" : lfo.settings().on_times_ten() ? "t" : "";
    }
    for (const auto& envelope : view_.envelopes) {
        structure += ",e" + std::to_string(static_cast<std::uint64_t>(envelope.id));
    }
    for (const auto& sequencer : view_.sequencers) {
        structure += ",q" + std::to_string(static_cast<std::uint64_t>(sequencer.id));
        // A rate, or the length of a step in its place.
        structure += sequencer.settings().synced ? "s" : "";
    }
    for (const auto& follower : view_.followers) {
        structure += ",f" + std::to_string(static_cast<std::uint64_t>(follower.id));
        // A delay, or its note value in its place.
        structure += follower.settings().delay_synced ? "s" : "";
    }
    for (const auto& random : view_.randoms) {
        structure += ",r" + std::to_string(static_cast<std::uint64_t>(random.id));
        // A rate, or the length of a step in its place.
        structure += random.settings().synced ? "s" : "";
    }
    if (!view_.voices.empty()) {
        structure += ",v"
                     + std::to_string(static_cast<std::uint64_t>(view_.voices[0].source.device))
                     + "x" + std::to_string(view_.voices.size());
    }
    if (!view_.notes.empty()) {
        structure += ",n" + std::to_string(static_cast<std::uint64_t>(view_.notes[0].source.track));
    }
    for (const auto& macro : view_.macros) {
        structure += ",m" + std::to_string(static_cast<std::uint64_t>(macro.id));
    }
    // By its id where it has one: a Macro's name can change with each mapping.
    structure += ",s"
                 + (selected_macro() != nullptr
                        ? "m" + std::to_string(static_cast<std::uint64_t>(selected_macro()->id))
                        : view_.selected_name);
    for (const auto& amount : view_.amounts) {
        structure += ",a" + std::to_string(static_cast<std::uint64_t>(amount.id));
        if (amount.mode == engine::ModulationMode::range) {
            // Another CV output can have another span.
            structure += "r" + std::to_string(amount.maximum_control.max);
        }
    }
    if (structure != structure_) {
        structure_ = std::move(structure);
        rebuild();
    }
    show_values();
}

ModulationView::SourceRow& ModulationView::add_source(const engine::ModulationSource& source,
                                                      const engine::Modulator* modulator)
{
    SourceRow& row = *sources_.emplace_back(std::make_unique<SourceRow>(source, modulator));
    row.name.onClick = [this, source] {
        grabKeyboardFocus(); // for the keys of Copy and Duplicate
        model_.select(source);
        triggerAsyncUpdate();
    };
    row.map.onClick = [this, source] {
        if (view_.mapping == source) {
            model_.cancel_mapping();
        } else {
            model_.start_mapping(source);
        }
        triggerAsyncUpdate();
    };
    source_list_.addAndMakeVisible(row.name);
    source_list_.addAndMakeVisible(row.map);
    return row;
}

void ModulationView::rebuild()
{
    sources_.clear();
    amounts_.clear();
    for (const auto& lfo : view_.lfos) {
        SourceRow& row = add_source(lfo.id, &lfo.modulator);
        if (row.rate) {
            row.rate->onValueChange = [this, target = lfo.target, id = lfo.id,
                                       &slider = *row.rate] {
                done(model_.set_lfo_rate(target, id, slider.getValue(), slider.gesture()));
            };
            source_list_.addAndMakeVisible(*row.rate);
        } else {
            row.cycle->on_choice = [this, target = lfo.target, id = lfo.id, &menu = *row.cycle] {
                const auto index = static_cast<std::size_t>(menu.getSelectedItemIndex());
                done(model_.set_lfo_cycle(target, id, engine::lfo_cycle_words.at(index).value));
            };
            source_list_.addAndMakeVisible(*row.cycle);
        }
        row.remove->onClick = [this, target = lfo.target, id = lfo.id] {
            done(model_.remove_lfo(target, id));
        };
        source_list_.addAndMakeVisible(*row.remove);
    }
    for (const auto& envelope : view_.envelopes) {
        SourceRow& row = add_source(envelope.id, &envelope.modulator);
        row.remove->onClick = [this, target = envelope.target, id = envelope.id] {
            done(model_.remove_modulator(target, id));
        };
        source_list_.addAndMakeVisible(*row.trigger);
        source_list_.addAndMakeVisible(*row.remove);
    }
    for (const auto& sequencer : view_.sequencers) {
        SourceRow& row = add_source(sequencer.id, &sequencer.modulator);
        row.remove->onClick = [this, target = sequencer.target, id = sequencer.id] {
            done(model_.remove_modulator(target, id));
        };
        source_list_.addAndMakeVisible(*row.trigger);
        source_list_.addAndMakeVisible(*row.remove);
    }
    for (const auto& follower : view_.followers) {
        SourceRow& row = add_source(follower.id, &follower.modulator);
        row.remove->onClick = [this, target = follower.target, id = follower.id] {
            done(model_.remove_modulator(target, id));
        };
        source_list_.addAndMakeVisible(*row.trigger);
        source_list_.addAndMakeVisible(*row.remove);
    }
    for (const auto& random : view_.randoms) {
        SourceRow& row = add_source(random.id, &random.modulator);
        row.remove->onClick = [this, target = random.target, id = random.id] {
            done(model_.remove_modulator(target, id));
        };
        source_list_.addAndMakeVisible(*row.trigger);
        source_list_.addAndMakeVisible(*row.remove);
    }
    for (const auto& voice : view_.voices) {
        add_source(voice.source);
    }
    for (const auto& note : view_.notes) {
        add_source(note.source);
    }
    for (const auto& macro : view_.macros) {
        SourceRow& row = add_source(macro.id);
        row.value->onValueChange = [this, id = macro.id, &slider = *row.value] {
            done(model_.set_macro_value(id, slider.getValue(), slider.gesture()));
        };
        row.modulated->map.onClick = [this, id = macro.id] { done(model_.click_macro(id)); };
        row.remove->onClick = [this, id = macro.id] { done(model_.remove_macro(id)); };
        source_list_.addAndMakeVisible(*row.value);
        source_list_.addChildComponent(row.modulated->now);
        source_list_.addChildComponent(row.modulated->map); // over the slider
        source_list_.addAndMakeVisible(*row.remove);
    }
    for (const auto& amount : view_.amounts) {
        auto row = std::make_unique<AmountRow>(amount);
        const engine::AmountId id = amount.id;
        if (amount.mode == engine::ModulationMode::offset) {
            row->strength->onValueChange = [this, id, &slider = *row->strength] {
                done(model_.set_strength(
                    id, ModulationModel::strength_from_control(slider.getValue()),
                    slider.gesture()));
            };
            row->map->onClick = [this, id] { done(model_.click_amount(id)); };
            amount_list_.addAndMakeVisible(*row->strength);
            amount_list_.addChildComponent(*row->map); // over the slider
            amount_list_.addChildComponent(row->modulated);
        } else {
            row->minimum->onValueChange = [this, id, &slider = *row->minimum] {
                done(model_.set_minimum(id, slider.getValue(), slider.gesture()));
            };
            row->maximum->onValueChange = [this, id, &slider = *row->maximum] {
                done(model_.set_maximum(id, slider.getValue(), slider.gesture()));
            };
            amount_list_.addAndMakeVisible(*row->minimum);
            amount_list_.addAndMakeVisible(*row->maximum);
        }
        row->curve.onValueChange = [this, id, &slider = row->curve] {
            done(model_.set_curve(id, ModulationModel::curve_from_control(slider.getValue()),
                                  slider.gesture()));
        };
        row->polarity.onClick = [this, id, &button = row->polarity] {
            done(model_.set_unipolar(id, !button.getToggleState()));
        };
        row->mode.onClick = [this, id, offset = amount.mode == engine::ModulationMode::offset] {
            done(model_.set_mode(id, offset ? engine::ModulationMode::range
                                            : engine::ModulationMode::offset));
        };
        row->remove.onClick = [this, id] { done(model_.remove_amount(id)); };
        amount_list_.addAndMakeVisible(row->destination);
        amount_list_.addChildComponent(row->lateness);
        amount_list_.addChildComponent(row->voices);
        amount_list_.addAndMakeVisible(row->curve);
        if (amount.mode == engine::ModulationMode::offset && !amount.source_unipolar) {
            amount_list_.addAndMakeVisible(row->polarity);
        }
        amount_list_.addAndMakeVisible(row->mode);
        amount_list_.addAndMakeVisible(row->remove);
        amounts_.push_back(std::move(row));
    }
    resized();
    repaint();
    // A newly selected Source, such as an LFO just added, comes into view.
    if (view_.selected != revealed_) {
        revealed_ = view_.selected;
        for (std::size_t n = 0; n < sources_.size(); ++n) {
            if (sources_[n]->source == revealed_) {
                const int top = static_cast<int>(n) * (row_height + row_gap);
                const int bottom = top + row_height + row_gap;
                const int seen = source_view_.getViewPositionY();
                source_view_.setViewPosition(
                    0, std::max(std::min(seen, top), bottom - source_view_.getHeight()));
            }
        }
    }
}

const ModulationModel::LfoView* ModulationView::selected_lfo() const
{
    const auto found = std::ranges::find_if(view_.lfos, [this](const auto& lfo) {
        return view_.selected == engine::ModulationSource{lfo.id};
    });
    return found == view_.lfos.end() ? nullptr : &*found;
}

const ModulationModel::MacroView* ModulationView::selected_macro() const
{
    const auto found = std::ranges::find_if(view_.macros, [this](const auto& macro) {
        return view_.selected == engine::ModulationSource{macro.id};
    });
    return found == view_.macros.end() ? nullptr : &*found;
}

const ModulationModel::EnvelopeView* ModulationView::selected_envelope() const
{
    const auto found = std::ranges::find_if(view_.envelopes, [this](const auto& envelope) {
        return view_.selected == engine::ModulationSource{envelope.id};
    });
    return found == view_.envelopes.end() ? nullptr : &*found;
}

const ModulationModel::SequencerView* ModulationView::selected_sequencer() const
{
    const auto found = std::ranges::find_if(view_.sequencers, [this](const auto& sequencer) {
        return view_.selected == engine::ModulationSource{sequencer.id};
    });
    return found == view_.sequencers.end() ? nullptr : &*found;
}

const ModulationModel::RandomView* ModulationView::selected_random() const
{
    const auto found = std::ranges::find_if(view_.randoms, [this](const auto& random) {
        return view_.selected == engine::ModulationSource{random.id};
    });
    return found == view_.randoms.end() ? nullptr : &*found;
}

const ModulationModel::FollowerView* ModulationView::selected_follower() const
{
    const auto found = std::ranges::find_if(view_.followers, [this](const auto& follower) {
        return view_.selected == engine::ModulationSource{follower.id};
    });
    return found == view_.followers.end() ? nullptr : &*found;
}

std::optional<ModulationView::SelectedModulator> ModulationView::selected_modulator() const
{
    if (const ModulationModel::FollowerView* const follower = selected_follower()) {
        return SelectedModulator{follower->target, follower->id, &follower->modulator};
    }
    if (const ModulationModel::LfoView* const lfo = selected_lfo()) {
        return SelectedModulator{lfo->target, lfo->id, &lfo->modulator};
    }
    if (const ModulationModel::EnvelopeView* const envelope = selected_envelope()) {
        return SelectedModulator{envelope->target, envelope->id, &envelope->modulator};
    }
    if (const ModulationModel::SequencerView* const sequencer = selected_sequencer()) {
        return SelectedModulator{sequencer->target, sequencer->id, &sequencer->modulator};
    }
    if (const ModulationModel::RandomView* const random = selected_random()) {
        return SelectedModulator{random->target, random->id, &random->modulator};
    }
    return std::nullopt;
}

template <class Edit>
void ModulationView::edit_lfo(Edit&& edit)
{
    if (const ModulationModel::LfoView* const lfo = selected_lfo()) {
        done(std::forward<Edit>(edit)(*lfo));
    }
}

template <class Edit>
void ModulationView::edit_envelope(Edit&& edit)
{
    if (const ModulationModel::EnvelopeView* const envelope = selected_envelope()) {
        done(std::forward<Edit>(edit)(*envelope));
    }
}

template <class Edit>
void ModulationView::edit_sequencer(Edit&& edit)
{
    if (const ModulationModel::SequencerView* const sequencer = selected_sequencer()) {
        done(std::forward<Edit>(edit)(*sequencer));
    }
}

template <class Edit>
void ModulationView::edit_random(Edit&& edit)
{
    if (const ModulationModel::RandomView* const random = selected_random()) {
        done(std::forward<Edit>(edit)(*random));
    }
}

template <class Edit>
void ModulationView::edit_follower(Edit&& edit)
{
    if (const ModulationModel::FollowerView* const follower = selected_follower()) {
        done(std::forward<Edit>(edit)(*follower));
    }
}

template <class Edit>
void ModulationView::edit_modulator(Edit&& edit)
{
    if (const auto selected = selected_modulator()) {
        done(std::forward<Edit>(edit)(*selected));
    }
}

bool ModulationView::show_modulator()
{
    const auto selected = selected_modulator();
    if (!selected) {
        trace_.follow(std::nullopt, {});
        return false;
    }
    const engine::Modulator& modulator = *selected->modulator;
    const juce::String kind = engine::modulator_kind_name(modulator.kind);
    lfo_name_.setTitle(kind + " name");
    if (!lfo_name_.isBeingEdited()) {
        lfo_name_.setText(juce::String::fromUTF8(modulator.name.c_str()),
                          juce::dontSendNotification);
    }
    on_.setToggleState(modulator.on, juce::dontSendNotification);
    const juce::Colour colour = modulator.colour ? juce_colour(*modulator.colour)
                                                 : juce::Colours::darkcyan.brighter(0.4f);
    colour_.setColour(juce::TextButton::buttonColourId, colour.withAlpha(0.6f));
    trace_.follow(selected->id, modulator.on ? colour : colour.withSaturation(0.0f));
    per_voice_.setToggleState(view_.per_voice, juce::dontSendNotification);
    bool relaid = per_voice_.isVisible() != view_.can_be_per_voice;
    per_voice_.setVisible(view_.can_be_per_voice);
    relaid = show_lfo() || show_envelope() || show_sequencer() || show_random() || show_follower()
             || relaid;
    if (view_.per_voice) {
        // Its notes start it, and each has its own.
        for (juce::Component* const control :
             std::initializer_list<juce::Component*>{&retrigger_, &trigger_, &press_, &legato_,
                                                     &sequencer_trigger_, &sequencer_press_,
                                                     &random_trigger_, &random_press_}) {
            control->setEnabled(false);
        }
    } else {
        for (juce::Component* const control :
             std::initializer_list<juce::Component*>{&trigger_, &press_, &legato_,
                                                     &sequencer_trigger_, &random_trigger_}) {
            control->setEnabled(true);
        }
    }
    return relaid;
}

bool ModulationView::show_follower()
{
    const ModulationModel::FollowerView* const follower = selected_follower();
    if (follower == nullptr) {
        return false;
    }
    const engine::Follower& settings = follower->settings();
    // Its own track, or Main for one on the Project, then Main and each track.
    follower_sources_.clear();
    juce::StringArray names;
    int chosen = 1;
    if (follower->target.track) {
        follower_sources_.emplace_back(std::nullopt);
        names.add("Own track");
    }
    for (const TrackChoice& choice : model_.follower_sources()) {
        follower_sources_.emplace_back(choice.id);
        names.add(juce::String::fromUTF8(choice.name.c_str()));
        if (settings.source == choice.id) {
            chosen = names.size();
        }
    }
    (void)follower_source_.offer(names, chosen);
    follower_tap_.follow(tap_item(settings.tap));
    follower_detect_.follow(static_cast<int>(settings.detect) + 1);
    follower_scale_.follow(static_cast<int>(settings.scale) + 1);
    const auto note = std::ranges::find(engine::follower_delay_words, settings.delay_note,
                                        &engine::SettingWord<engine::LfoCycle>::value);
    follower_delay_note_.follow(static_cast<int>(note - engine::follower_delay_words.begin()) + 1);
    follower_low_cut_.setToggleState(settings.low_cut, juce::dontSendNotification);
    follower_high_cut_.setToggleState(settings.high_cut, juce::dontSendNotification);
    follower_sync_.setToggleState(settings.delay_synced, juce::dontSendNotification);
    // Its own settings are no Destination for it; nor is a delay it does not use.
    const bool mappable = view_.mapping.has_value()
                          && *view_.mapping != engine::ModulationSource{follower->id};
    bool relaid = false;
    for (std::size_t n = 0; n < follower_controls_.size(); ++n) {
        FollowerControl& control = *follower_controls_[n];
        const bool delay = control.setting == engine::FollowerSetting::delay;
        control.slider.follow(
            ModulationModel::follower_control_value(follower->modulator, control.setting));
        const bool moved = control.modulated.show(
            control.slider, follower->modulation[n],
            [&control](double value) {
                return control.slider.getTextFromValue(
                    ModulationModel::follower_control_from_setting(control.setting, value));
            },
            mappable && !(delay && settings.delay_synced));
        if (!follower->modulation[n].driven) {
            control.slider.setEnabled(true);
        }
        relaid = relaid || moved;
    }
    return relaid;
}

void ModulationView::show_triggers(ChoiceBox& box,
                                   const std::vector<ModulationModel::TriggerView>& triggers,
                                   const engine::ModulatorTrigger& trigger)
{
    juce::StringArray names;
    int chosen = 0;
    for (const auto& choice : triggers) {
        names.add(juce::String::fromUTF8(choice.name.c_str()));
        if (choice.trigger == trigger) {
            chosen = names.size();
        }
    }
    (void)box.offer(names, chosen);
}

bool ModulationView::show_sequencer()
{
    const ModulationModel::SequencerView* const sequencer = selected_sequencer();
    if (sequencer == nullptr) {
        return false;
    }
    const engine::StepSequencer& settings = sequencer->settings();
    int& picked = picked_steps_[sequencer->id];
    picked = std::clamp(picked, 0, settings.count - 1);
    step_display_.show(settings, picked);
    step_label_.setText("Step " + juce::String(picked + 1), juce::dontSendNotification);
    step_value_.follow(std::round(settings.steps[static_cast<std::size_t>(picked)] * 100.0));
    step_count_.follow(settings.count);
    const auto direction = std::ranges::find(engine::step_direction_words, settings.direction,
                                             &engine::SettingWord<engine::StepDirection>::value);
    direction_.follow(static_cast<int>(direction - engine::step_direction_words.begin()) + 1);
    const auto length = std::ranges::find(engine::lfo_cycle_words, settings.length,
                                          &engine::SettingWord<engine::LfoCycle>::value);
    length_.follow(static_cast<int>(length - engine::lfo_cycle_words.begin()) + 1);
    sequencer_sync_.setToggleState(settings.synced, juce::dontSendNotification);
    sequencer_press_.setEnabled(!settings.synced);
    show_triggers(sequencer_trigger_, sequencer->triggers, sequencer->modulator.trigger);
    // Its own settings are no Destination for it; nor is a rate it does not use.
    const bool mappable = view_.mapping.has_value()
                          && *view_.mapping != engine::ModulationSource{sequencer->id};
    bool relaid = false;
    for (std::size_t n = 0; n < sequencer_controls_.size(); ++n) {
        SequencerControl& control = *sequencer_controls_[n];
        const bool rate = control.setting == ModulationModel::SequencerSetting::rate;
        control.slider.follow(
            ModulationModel::sequencer_control_value(sequencer->modulator, control.setting));
        const bool moved = control.modulated.show(
            control.slider, sequencer->modulation[n],
            [&control](double value) {
                return control.slider.getTextFromValue(
                    ModulationModel::sequencer_control_from_setting(control.setting, value));
            },
            mappable && !(rate && settings.synced));
        if (!sequencer->modulation[n].driven) {
            control.slider.setEnabled(true);
        }
        relaid = relaid || moved;
    }
    return relaid;
}

bool ModulationView::show_random()
{
    const ModulationModel::RandomView* const random = selected_random();
    if (random == nullptr) {
        return false;
    }
    const engine::RandomModulator& settings = random->settings();
    const auto character =
        std::ranges::find(engine::random_character_words, settings.character,
                          &engine::SettingWord<engine::RandomCharacter>::value);
    character_.follow(static_cast<int>(character - engine::random_character_words.begin()) + 1);
    const auto length = std::ranges::find(engine::lfo_cycle_words, settings.length,
                                          &engine::SettingWord<engine::LfoCycle>::value);
    random_length_.follow(static_cast<int>(length - engine::lfo_cycle_words.begin()) + 1);
    random_sync_.setToggleState(settings.synced, juce::dontSendNotification);
    random_press_.setEnabled(!settings.synced);
    show_triggers(random_trigger_, random->triggers, random->modulator.trigger);
    // Its own settings are no Destination for it; nor is a rate it does not use.
    const bool mappable = view_.mapping.has_value()
                          && *view_.mapping != engine::ModulationSource{random->id};
    bool relaid = false;
    for (std::size_t n = 0; n < random_controls_.size(); ++n) {
        RandomControl& control = *random_controls_[n];
        const bool rate = control.setting == ModulationModel::RandomSetting::rate;
        control.slider.follow(
            ModulationModel::random_control_value(random->modulator, control.setting));
        const bool moved = control.modulated.show(
            control.slider, random->modulation[n],
            [&control](double value) {
                return control.slider.getTextFromValue(
                    ModulationModel::random_control_from_setting(control.setting, value));
            },
            mappable && !(rate && settings.synced));
        if (!random->modulation[n].driven) {
            // Glide and Step Size do nothing for some Characters, and say so.
            control.slider.setEnabled(ModulationModel::uses(settings.character, control.setting));
        }
        relaid = relaid || moved;
    }
    return relaid;
}

bool ModulationView::show_envelope()
{
    const ModulationModel::EnvelopeView* const envelope = selected_envelope();
    if (envelope == nullptr) {
        return false;
    }
    const engine::Envelope& settings = envelope->settings();
    const auto mode = std::ranges::find(engine::envelope_mode_words, settings.mode,
                                        &engine::SettingWord<engine::EnvelopeMode>::value);
    mode_.follow(static_cast<int>(mode - engine::envelope_mode_words.begin()) + 1);
    show_triggers(trigger_, envelope->triggers, envelope->modulator.trigger);
    from_zero_.setToggleState(settings.from_zero, juce::dontSendNotification);
    legato_.setToggleState(settings.legato, juce::dontSendNotification);
    // Its own settings are no Destination for it.
    const bool mappable = view_.mapping.has_value()
                          && *view_.mapping != engine::ModulationSource{envelope->id};
    bool relaid = false;
    for (std::size_t n = 0; n < envelope_controls_.size(); ++n) {
        EnvelopeControl& control = *envelope_controls_[n];
        control.slider.follow(
            ModulationModel::envelope_control_value(envelope->modulator, control.setting));
        const bool moved = control.modulated.show(
            control.slider, envelope->modulation[n],
            [&control](double value) {
                return control.slider.getTextFromValue(
                    ModulationModel::envelope_control_from_setting(control.setting, value));
            },
            mappable);
        if (!envelope->modulation[n].driven) {
            control.slider.setEnabled(true);
        }
        relaid = relaid || moved;
    }
    return relaid;
}

bool ModulationView::show_lfo()
{
    const ModulationModel::LfoView* const lfo = selected_lfo();
    if (lfo == nullptr) {
        return false;
    }
    const engine::Modulator& modulator = lfo->modulator;
    const engine::Lfo& settings = lfo->settings();
    const auto waveform = std::ranges::find(engine::lfo_waveform_words, settings.waveform,
                                            &engine::SettingWord<engine::LfoWaveform>::value);
    waveform_.follow(static_cast<int>(waveform - engine::lfo_waveform_words.begin()) + 1);
    hold_.setToggleState(settings.hold, juce::dontSendNotification);
    sync_.setToggleState(settings.synced, juce::dontSendNotification);
    times_ten_.setToggleState(settings.on_times_ten(), juce::dontSendNotification);
    times_ten_.setEnabled(!settings.synced);
    retrigger_.setEnabled(!settings.synced && !settings.hold);
    // Its own settings are no Destination for it.
    const bool mappable = view_.mapping.has_value()
                          && *view_.mapping != engine::ModulationSource{lfo->id};
    bool relaid = false;
    for (std::size_t n = 0; n < lfo_controls_.size(); ++n) {
        LfoControl& control = *lfo_controls_[n];
        control.slider.follow(ModulationModel::lfo_control_value(modulator, control.setting));
        // LFO-4: not every waveform takes them all.
        const bool taken = ModulationModel::takes(settings, control.setting);
        control.label.setEnabled(taken);
        const bool moved = control.modulated.show(
            control.slider, lfo->modulation[n],
            [&control](double value) {
                return control.slider.getTextFromValue(
                    ModulationModel::lfo_control_from_setting(control.setting, value));
            },
            mappable);
        if (!lfo->modulation[n].driven) {
            control.slider.setEnabled(taken);
        }
        relaid = relaid || moved;
    }
    return relaid;
}

void ModulationView::show_colour_menu()
{
    const auto lfo = selected_modulator();
    if (!lfo) {
        return;
    }
    juce::Component::SafePointer<ModulationView> self(this);
    const auto choose = [self, target = lfo->target,
                         id = lfo->id](std::optional<engine::Colour> colour) {
        if (self != nullptr) {
            self->done(self->model_.set_modulator_colour(target, id, colour));
        }
    };
    juce::PopupMenu menu;
    menu.addItem("Default", true, !lfo->modulator->colour.has_value(),
                 [choose] { choose(std::nullopt); });
    for (const NamedColour& named : colour_choices()) {
        juce::PopupMenu::Item item(juce::String(named.name));
        item.setColour(juce_colour(named.colour))
            .setTicked(lfo->modulator->colour == named.colour)
            .setAction([choose, colour = named.colour] { choose(colour); });
        menu.addItem(item);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&colour_));
}

void ModulationView::show_macro_colour_menu()
{
    const ModulationModel::MacroView* const macro = selected_macro();
    if (macro == nullptr) {
        return;
    }
    juce::Component::SafePointer<ModulationView> self(this);
    const auto choose = [self, id = macro->id](std::optional<engine::Colour> colour) {
        if (self != nullptr) {
            self->done(self->model_.set_macro_colour(id, colour));
        }
    };
    juce::PopupMenu menu;
    menu.addItem("Default", true, !macro->colour.has_value(), [choose] { choose(std::nullopt); });
    for (const NamedColour& named : colour_choices()) {
        juce::PopupMenu::Item item(juce::String(named.name));
        item.setColour(juce_colour(named.colour))
            .setTicked(macro->colour == named.colour)
            .setAction([choose, colour = named.colour] { choose(colour); });
        menu.addItem(item);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&macro_colour_));
}

void ModulationView::show_macro()
{
    const ModulationModel::MacroView* const macro = selected_macro();
    if (macro == nullptr) {
        return;
    }
    if (!macro_name_.isBeingEdited()) {
        // Its own name, or in grey the one it goes by.
        macro_name_.setText(
            juce::String::fromUTF8((macro->own_name.empty() ? macro->name : macro->own_name).c_str()),
            juce::dontSendNotification);
        macro_name_.setColour(juce::Label::textColourId, macro->own_name.empty()
                                                             ? juce::Colours::grey
                                                             : juce::Colours::white);
    }
    macro_colour_.setColour(juce::TextButton::buttonColourId,
                            macro->colour ? juce_colour(*macro->colour).withAlpha(0.6f)
                                          : getLookAndFeel().findColour(
                                                juce::TextButton::buttonColourId));
}

std::optional<engine::ModulatorId> ModulationView::modulator_shown() const
{
    const auto selected = selected_modulator();
    return selected ? std::optional(selected->id) : std::nullopt;
}

void ModulationView::duplicate_shown()
{
    if (const auto selected = selected_modulator()) {
        done(model_.duplicate_modulator(selected->target, selected->id, false));
    }
}

void ModulationView::show_duplicate_menu()
{
    const auto lfo = selected_modulator();
    if (!lfo) {
        return;
    }
    juce::Component::SafePointer<ModulationView> self(this);
    const auto duplicate = [self, target = lfo->target, id = lfo->id](bool with_amounts) {
        return [self, target, id, with_amounts] {
            if (self != nullptr) {
                self->done(self->model_.duplicate_modulator(target, id, with_amounts));
            }
        };
    };
    juce::PopupMenu menu;
    menu.addItem("With Its Mappings", duplicate(true));
    menu.addItem("Without Mappings", duplicate(false));
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&duplicate_));
}

void ModulationView::show_move_menu()
{
    const auto lfo = selected_modulator();
    if (!lfo) {
        return;
    }
    juce::Component::SafePointer<ModulationView> self(this);
    juce::PopupMenu menu;
    for (const auto& owner : view_.owners) {
        menu.addItem(juce::String::fromUTF8(owner.name.c_str()), owner.target != lfo->target,
                     owner.target == lfo->target,
                     [self, target = lfo->target, id = lfo->id, to = owner.target] {
                         if (self != nullptr) {
                             self->done(self->model_.move_modulator(target, id, to));
                         }
                     });
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&move_));
}

bool ModulationView::maps_from_elsewhere() const
{
    return view_.mapping
           && std::ranges::none_of(sources_, [this](const std::unique_ptr<SourceRow>& row) {
                  return row->source == *view_.mapping;
              });
}

void ModulationView::show_source(SourceRow& row, const std::string& name)
{
    const auto title = juce::String::fromUTF8(name.c_str());
    row.name.setButtonText(title);
    row.name.setTitle(title);
    row.map.setTitle("Map " + title);
    if (row.remove) {
        row.remove->setTitle("Remove " + title);
        if (row.trigger) {
            row.trigger->setTitle(title + " trigger");
        } else if (row.value) {
            row.value->setTitle(title + " value");
            row.modulated->now.setTitle(title + " value now");
            row.modulated->map.setTitle("Map " + title + " value");
        } else {
            (row.rate ? static_cast<juce::Component&>(*row.rate) : *row.cycle)
                .setTitle(title + " rate");
        }
    }
    row.name.setToggleState(view_.selected == row.source, juce::dontSendNotification);
    if (const auto* id = std::get_if<engine::ModulatorId>(&row.source)) {
        const engine::Modulator* modulator = nullptr;
        const auto lfo = std::ranges::find(view_.lfos, *id, &ModulationModel::LfoView::id);
        const auto envelope =
            std::ranges::find(view_.envelopes, *id, &ModulationModel::EnvelopeView::id);
        const auto sequencer =
            std::ranges::find(view_.sequencers, *id, &ModulationModel::SequencerView::id);
        if (lfo != view_.lfos.end()) {
            modulator = &lfo->modulator;
        } else if (envelope != view_.envelopes.end()) {
            modulator = &envelope->modulator;
        } else if (sequencer != view_.sequencers.end()) {
            modulator = &sequencer->modulator;
        } else if (const auto follower = std::ranges::find(view_.followers, *id,
                                                           &ModulationModel::FollowerView::id);
                   follower != view_.followers.end()) {
            modulator = &follower->modulator;
        } else if (const auto random =
                       std::ranges::find(view_.randoms, *id, &ModulationModel::RandomView::id);
                   random != view_.randoms.end()) {
            modulator = &random->modulator;
        }
        if (modulator != nullptr) {
            // Its colour, and dimmed while it is off.
            const auto& colour = modulator->colour;
            row.name.setColour(juce::TextButton::buttonColourId,
                               colour ? juce_colour(*colour).withAlpha(0.5f)
                                      : getLookAndFeel().findColour(
                                            juce::TextButton::buttonColourId));
            row.name.setAlpha(modulator->on ? 1.0f : 0.5f);
        }
    }
    const bool picked = view_.mapping == row.source;
    row.map.setButtonText(picked ? "Cancel" : "Map");
    row.map.setToggleState(picked, juce::dontSendNotification);
}

void ModulationView::show_touched()
{
    if (touched_.isVisible() != view_.touched.has_value()) {
        touched_.setVisible(view_.touched.has_value());
        resized(); // the panel's title makes room for it
    }
    if (view_.touched) {
        const auto name = juce::String::fromUTF8(view_.touched->name.c_str());
        touched_.setButtonText((view_.touched->mappable ? "Map " : "Touched: ") + name);
        touched_.setTooltip("The parameter last touched in a plugin's window, " + name
                            + ". Press Map on a Source, then this, to modulate it");
        touched_.setEnabled(view_.touched->mappable);
    }
}

void ModulationView::show_values()
{
    add_track_lfo_.setEnabled(view_.track.has_value());
    add_track_envelope_.setEnabled(view_.track.has_value());
    add_track_sequencer_.setEnabled(view_.track.has_value());
    add_track_follower_.setEnabled(view_.track.has_value());
    add_track_random_.setEnabled(view_.track.has_value());
    cancel_.setVisible(maps_from_elsewhere());
    show_touched();
    // The rows were built for these lists (refresh()).
    for (std::size_t n = 0; n < view_.lfos.size(); ++n) {
        const auto& lfo = view_.lfos[n];
        show_source(*sources_[n], lfo.name);
        if (sources_[n]->rate) {
            sources_[n]->rate->follow(lfo.settings().rate_hz);
        } else {
            const auto cycle = std::ranges::find(engine::lfo_cycle_words, lfo.settings().cycle,
                                                 &engine::SettingWord<engine::LfoCycle>::value);
            sources_[n]->cycle->follow(
                static_cast<int>(cycle - engine::lfo_cycle_words.begin()) + 1);
        }
    }
    const std::size_t lfos = view_.lfos.size();
    for (std::size_t n = 0; n < view_.envelopes.size(); ++n) {
        const auto& envelope = view_.envelopes[n];
        SourceRow& row = *sources_[lfos + n];
        show_source(row, envelope.name);
        row.trigger->setText(juce::String::fromUTF8(envelope.trigger_name.c_str()),
                             juce::dontSendNotification);
    }
    const std::size_t envelopes = lfos + view_.envelopes.size();
    for (std::size_t n = 0; n < view_.sequencers.size(); ++n) {
        const auto& sequencer = view_.sequencers[n];
        SourceRow& row = *sources_[envelopes + n];
        show_source(row, sequencer.name);
        row.trigger->setText(sequencer.settings().synced
                                 ? juce::String("Synced")
                                 : juce::String::fromUTF8(sequencer.trigger_name.c_str()),
                             juce::dontSendNotification);
    }
    const std::size_t sequencers = envelopes + view_.sequencers.size();
    for (std::size_t n = 0; n < view_.followers.size(); ++n) {
        const auto& follower = view_.followers[n];
        SourceRow& row = *sources_[sequencers + n];
        show_source(row, follower.name);
        row.trigger->setText(juce::String::fromUTF8(follower.source_name.c_str()),
                             juce::dontSendNotification);
    }
    const std::size_t followers = sequencers + view_.followers.size();
    for (std::size_t n = 0; n < view_.randoms.size(); ++n) {
        const auto& random = view_.randoms[n];
        SourceRow& row = *sources_[followers + n];
        show_source(row, random.name);
        row.trigger->setText(random.settings().synced
                                 ? juce::String("Synced")
                                 : juce::String::fromUTF8(random.trigger_name.c_str()),
                             juce::dontSendNotification);
    }
    const std::size_t modulators = followers + view_.randoms.size();
    for (std::size_t n = 0; n < view_.voices.size(); ++n) {
        show_source(*sources_[modulators + n], view_.voices[n].name);
    }
    const std::size_t of_devices = modulators + view_.voices.size();
    for (std::size_t n = 0; n < view_.notes.size(); ++n) {
        show_source(*sources_[of_devices + n], view_.notes[n].name);
    }
    // A row or a setting has made or lost room for a value moving.
    bool relaid = show_modulator();
    show_macro();
    const std::size_t voices = of_devices + view_.notes.size();
    for (std::size_t n = 0; n < view_.macros.size(); ++n) {
        const auto& macro = view_.macros[n];
        SourceRow& row = *sources_[voices + n];
        show_source(row, macro.name);
        row.name.setColour(juce::TextButton::buttonColourId,
                           macro.colour ? juce_colour(*macro.colour).withAlpha(0.5f)
                                        : getLookAndFeel().findColour(
                                              juce::TextButton::buttonColourId));
        if (row.default_value != macro.default_value) {
            row.default_value = macro.default_value;
            row.value->set_spec(ModulationModel::macro_control(macro.default_value));
        }
        row.value->follow(macro.value);
        const bool moved = row.modulated->show(
            *row.value, macro.modulation,
            [&row](double value) { return row.value->getTextFromValue(100.0 * value); },
            view_.mapping.has_value() && view_.mapping != row.source);
        relaid = relaid || moved;
    }
    for (std::size_t n = 0; n < amounts_.size() && n < view_.amounts.size(); ++n) {
        const auto& amount = view_.amounts[n];
        AmountRow& row = *amounts_[n];
        // A track's name can be in any script.
        const auto destination = juce::String::fromUTF8(amount.destination.c_str());
        row.destination.setText(destination, juce::dontSendNotification);
        row.destination.setTitle("Destination " + juce::String(n + 1));
        const auto name_control = [&destination](juce::Component& control, const char* what) {
            control.setTitle(destination + " " + what);
        };
        name_control(row.curve, "curve");
        name_control(row.polarity, "polarity");
        name_control(row.mode, "mode");
        row.remove.setTitle("Remove " + destination);
        row.destination.setTooltip(destination); // the row may be too narrow for it
        row.lateness.setTitle(destination + " lateness");
        row.lateness.setText(juce::String(amount.lateness), juce::dontSendNotification);
        if (row.lateness.isVisible() == amount.lateness.empty()) {
            row.lateness.setVisible(!amount.lateness.empty());
            relaid = true;
        }
        row.voices.setTitle(destination + " voices");
        row.voices.setText(juce::String(amount.voices), juce::dontSendNotification);
        if (row.voices.isVisible() == amount.voices.empty()) {
            row.voices.setVisible(!amount.voices.empty());
            relaid = true;
        }
        if (row.strength) {
            name_control(*row.strength, "strength");
            name_control(row.modulated, "strength now");
            row.map->setTitle("Map " + destination + " strength");
            row.strength->follow(ModulationModel::control_from_strength(amount.strength));
            // MOD-6: the mark, and the value moving.
            const bool moved = show_modulation(
                *row.strength, row.modulated, amount.modulation, [&](double strength) {
                    return row.strength->getTextFromValue(
                        ModulationModel::control_from_strength(strength));
                });
            relaid = relaid || moved;
            row.map->setVisible(view_.mapping.has_value());
        } else {
            name_control(*row.minimum, "minimum");
            name_control(*row.maximum, "maximum");
            row.minimum->follow(amount.minimum);
            row.maximum->follow(amount.maximum);
        }
        row.curve.follow(ModulationModel::control_from_curve(amount.curve));
        row.polarity.setButtonText(amount.unipolar ? "Unipolar" : "Bipolar");
        row.polarity.setToggleState(amount.unipolar, juce::dontSendNotification);
    }
    if (relaid) {
        resized();
    }
    juce::String panel = "Mappings";
    if (maps_from_elsewhere()) {
        panel = "Click a volume, a pan, a mute, a CV level, a voice's pitch, a plugin's "
                "parameter or a strength to map "
                + juce::String::fromUTF8(view_.mapping_source.c_str());
    } else if (view_.selected) {
        panel = juce::String::fromUTF8(view_.selected_name.c_str()) + " mappings";
        if (view_.mapping) {
            panel += ": click a volume, a pan, a mute, a CV level, a voice's pitch, a plugin's "
                     "parameter or a strength";
        } else if (view_.amounts.empty()) {
            panel += ": none (press Map)";
        }
    } else if (!sources_.empty()) {
        panel += ": pick a Source";
    }
    if (view_.mapping_per_voice) {
        panel += " (mono, but for what has a value for each note)";
    }
    panel_title_.setText(panel, juce::dontSendNotification);
}

void ModulationView::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.1f));
    g.setColour(juce::Colours::grey.withAlpha(0.4f));
    g.drawVerticalLine(sources_width + 4, 2.0f, static_cast<float>(getHeight() - 2));
    if (!message_.empty()) {
        g.setColour(juce::Colours::orange);
        g.drawFittedText(juce::String(message_),
                         getLocalBounds().removeFromBottom(row_height).reduced(4, 0),
                         juce::Justification::centredLeft, 1, 1.0f);
    }
}

std::vector<PaintedPart> ModulationView::painted_parts() const
{
    if (message_.empty()) {
        return {};
    }
    return {{.role = "text",
             .name = "Message",
             .value = juce::String(message_),
             .bounds = getLocalBounds().removeFromBottom(row_height).reduced(4, 0)}};
}

void ModulationView::resized()
{
    auto area = getLocalBounds().reduced(4, 2);
    if (!message_.empty()) {
        area.removeFromBottom(row_height);
    }
    auto left = area.removeFromLeft(sources_width);
    area.removeFromLeft(8);
    auto header = left.removeFromTop(title_height);
    add_track_lfo_.setBounds(header.removeFromRight(90));
    header.removeFromRight(4);
    add_project_lfo_.setBounds(header.removeFromRight(100));
    title_.setBounds(header);
    left.removeFromTop(row_gap);
    header = left.removeFromTop(title_height);
    add_track_envelope_.setBounds(header.removeFromRight(120));
    header.removeFromRight(4);
    add_project_envelope_.setBounds(header.removeFromRight(130));
    left.removeFromTop(row_gap);
    header = left.removeFromTop(title_height);
    add_track_sequencer_.setBounds(header.removeFromRight(120));
    header.removeFromRight(4);
    add_project_sequencer_.setBounds(header.removeFromRight(130));
    left.removeFromTop(row_gap);
    header = left.removeFromTop(title_height);
    add_track_follower_.setBounds(header.removeFromRight(120));
    header.removeFromRight(4);
    add_project_follower_.setBounds(header.removeFromRight(130));
    left.removeFromTop(row_gap);
    header = left.removeFromTop(title_height);
    add_track_random_.setBounds(header.removeFromRight(120));
    header.removeFromRight(4);
    add_project_random_.setBounds(header.removeFromRight(130));
    auto panel_header = area.removeFromTop(title_height);
    cancel_.setBounds(panel_header.removeFromRight(64));
    if (touched_.isVisible()) {
        panel_header.removeFromRight(4);
        touched_.setBounds(panel_header.removeFromRight(
            std::min(touched_width, panel_header.getWidth() / 2)));
    }
    panel_title_.setBounds(panel_header);
    const bool lfo = selected_lfo() != nullptr;
    const bool envelope = selected_envelope() != nullptr;
    const ModulationModel::SequencerView* const sequencer = selected_sequencer();
    const ModulationModel::FollowerView* const follower = selected_follower();
    const ModulationModel::RandomView* const random = selected_random();
    modulator_header_.setVisible(lfo || envelope || sequencer != nullptr || follower != nullptr
                                 || random != nullptr);
    random_settings_.setVisible(random != nullptr);
    follower_settings_.setVisible(follower != nullptr);
    lfo_settings_.setVisible(lfo);
    envelope_settings_.setVisible(envelope);
    sequencer_settings_.setVisible(sequencer != nullptr);
    from_zero_.setVisible(envelope);
    legato_.setVisible(envelope);
    if (modulator_header_.isVisible()) {
        // Its name and what can be done with it, then its output.
        area.removeFromTop(row_gap);
        modulator_header_.setBounds(area.removeFromTop(row_height));
        auto top = modulator_header_.getLocalBounds();
        lfo_name_.setBounds(top.removeFromLeft(110));
        for (auto [button, width] :
             {std::pair{&on_, 40}, std::pair{&colour_, 60}, std::pair{&duplicate_, 76},
              std::pair{&move_, 68}, std::pair{&presets_button_, 64}, std::pair{&from_zero_, 72}, std::pair{&legato_, 60},
              std::pair{&per_voice_, 72}}) {
            if (button->isVisible()) {
                top.removeFromLeft(row_gap);
                button->setBounds(top.removeFromLeft(width));
            }
        }
        top.removeFromLeft(row_gap);
        trace_.setBounds(top);
    }
    macro_header_.setVisible(selected_macro() != nullptr);
    if (macro_header_.isVisible()) {
        area.removeFromTop(row_gap);
        macro_header_.setBounds(area.removeFromTop(row_height));
        auto top = macro_header_.getLocalBounds();
        macro_name_.setBounds(top.removeFromLeft(200));
        top.removeFromLeft(row_gap);
        macro_colour_.setBounds(top.removeFromLeft(60));
        top.removeFromLeft(row_gap);
        macro_default_.setBounds(top.removeFromLeft(90));
    }
    // Lines of sliders, with a button or a list before those of each.
    constexpr std::size_t columns = 4;
    const auto lay_out_line = [](juce::Rectangle<int>& lines, juce::Component& first,
                                 int first_width) {
        auto line = lines.removeFromTop(row_height);
        lines.removeFromTop(row_gap);
        first.setBounds(line.removeFromLeft(first_width));
        line.removeFromLeft(row_gap);
        return line;
    };
    const auto lay_out_control = [](juce::Rectangle<int> cell, juce::Label& label,
                                    ValueSlider& slider, ModulatedControl& modulated) {
        label.setBounds(cell.removeFromLeft(label_width));
        if (modulated.now.isVisible()) {
            modulated.now.setBounds(cell.removeFromRight(curve_box_width));
        }
        slider.setBounds(cell);
        modulated.map.setBounds(cell);
    };
    if (lfo) {
        area.removeFromTop(row_gap);
        lfo_settings_.setBounds(area.removeFromTop(2 * row_height + row_gap));
        auto lines = lfo_settings_.getLocalBounds();
        juce::Rectangle<int> line;
        int column_width = 0;
        for (std::size_t n = 0; n < lfo_controls_.size(); ++n) {
            if (n % columns == 0) {
                line = lay_out_line(lines,
                                    n == 0 ? static_cast<juce::Component&>(waveform_) : hold_, 110);
                column_width = line.getWidth() / static_cast<int>(columns);
            }
            LfoControl& control = *lfo_controls_[n];
            lay_out_control(line.removeFromLeft(column_width), control.label, control.slider,
                            control.modulated);
        }
        // Where the next control would be.
        line.removeFromLeft(row_gap);
        const int width = line.getWidth();
        retrigger_.setBounds(line.removeFromLeft(width * 2 / 5).withTrimmedRight(row_gap));
        sync_.setBounds(line.removeFromLeft(width * 3 / 10).withTrimmedRight(row_gap));
        times_ten_.setBounds(line);
    }
    if (envelope) {
        area.removeFromTop(row_gap);
        envelope_settings_.setBounds(area.removeFromTop(3 * row_height + 2 * row_gap));
        auto lines = envelope_settings_.getLocalBounds();
        juce::Rectangle<int> line;
        int column_width = 0;
        for (std::size_t n = 0; n < envelope_controls_.size(); ++n) {
            if (n % columns == 0) {
                juce::Component& first = n == 0                 ? static_cast<juce::Component&>(mode_)
                                         : n == columns ? static_cast<juce::Component&>(trigger_)
                                                        : press_;
                line = lay_out_line(lines, first, 140);
                column_width = line.getWidth() / static_cast<int>(columns);
            }
            EnvelopeControl& control = *envelope_controls_[n];
            lay_out_control(line.removeFromLeft(column_width), control.label, control.slider,
                            control.modulated);
        }
    }
    if (sequencer != nullptr) {
        // Its steps, with the one picked and the count at their right; then its
        // settings, as an LFO's are.
        area.removeFromTop(row_gap);
        sequencer_settings_.setBounds(area.removeFromTop(4 * row_height + 3 * row_gap));
        auto lines = sequencer_settings_.getLocalBounds();
        auto steps = lines.removeFromTop(2 * row_height + row_gap);
        lines.removeFromTop(row_gap);
        auto beside = steps.removeFromRight(240);
        steps.removeFromRight(row_gap);
        step_display_.setBounds(steps);
        auto top = beside.removeFromTop(row_height);
        beside.removeFromTop(row_gap);
        step_label_.setBounds(top.removeFromLeft(label_width));
        step_value_.setBounds(top);
        shift_left_.setBounds(beside.removeFromLeft(28));
        beside.removeFromLeft(row_gap);
        shift_right_.setBounds(beside.removeFromLeft(28));
        beside.removeFromLeft(row_gap);
        count_label_.setBounds(beside.removeFromLeft(label_width - 8));
        step_count_.setBounds(beside);
        const bool synced = sequencer->settings().synced;
        juce::Rectangle<int> line;
        int column_width = 0;
        for (std::size_t n = 0; n < sequencer_controls_.size(); ++n) {
            if (n % columns == 0) {
                line = lay_out_line(lines,
                                    n == 0 ? static_cast<juce::Component&>(direction_)
                                           : sequencer_trigger_,
                                    140);
                column_width = line.getWidth() / static_cast<int>(columns);
            }
            SequencerControl& control = *sequencer_controls_[n];
            const auto cell = line.removeFromLeft(column_width);
            lay_out_control(cell, control.label, control.slider, control.modulated);
            if (control.setting == ModulationModel::SequencerSetting::rate) {
                // Synced, the length of a step in place of the rate.
                control.slider.setVisible(!synced);
                length_.setVisible(synced);
                length_.setBounds(cell.withTrimmedLeft(label_width));
            }
        }
        line.removeFromLeft(row_gap);
        const int width = line.getWidth();
        sequencer_sync_.setBounds(line.removeFromLeft(width * 3 / 10).withTrimmedRight(row_gap));
        sequencer_press_.setBounds(line.removeFromLeft(width * 2 / 5));
    }
    if (random != nullptr) {
        // How it moves and what starts it, each before a line of its settings.
        area.removeFromTop(row_gap);
        random_settings_.setBounds(area.removeFromTop(2 * row_height + row_gap));
        auto lines = random_settings_.getLocalBounds();
        const bool synced = random->settings().synced;
        juce::Rectangle<int> line;
        int column_width = 0;
        for (std::size_t n = 0; n < random_controls_.size(); ++n) {
            if (n % columns == 0) {
                line = lay_out_line(lines,
                                    n == 0 ? static_cast<juce::Component&>(character_)
                                           : random_trigger_,
                                    140);
                column_width = line.getWidth() / static_cast<int>(columns);
            }
            RandomControl& control = *random_controls_[n];
            const auto cell = line.removeFromLeft(column_width);
            lay_out_control(cell, control.label, control.slider, control.modulated);
            if (control.setting == ModulationModel::RandomSetting::rate) {
                // Synced, the length of a step in place of the rate.
                control.slider.setVisible(!synced);
                random_length_.setVisible(synced);
                random_length_.setBounds(cell.withTrimmedLeft(label_width));
            }
        }
        line.removeFromLeft(row_gap);
        const int width = line.getWidth();
        random_sync_.setBounds(line.removeFromLeft(width * 1 / 4).withTrimmedRight(row_gap));
        random_press_.setBounds(line.removeFromLeft(width * 2 / 5).withTrimmedRight(row_gap));
        reseed_.setBounds(line);
    }
    if (follower != nullptr) {
        // What it follows, where, and how it measures, each before a line of its
        // settings; then its scale and its switches.
        area.removeFromTop(row_gap);
        follower_settings_.setBounds(area.removeFromTop(3 * row_height + 2 * row_gap));
        auto lines = follower_settings_.getLocalBounds();
        const bool synced = follower->settings().delay_synced;
        const std::array<juce::Component*, 3> firsts{&follower_source_, &follower_tap_,
                                                     &follower_detect_};
        juce::Rectangle<int> line;
        int column_width = 0;
        for (std::size_t n = 0; n < follower_controls_.size(); ++n) {
            if (n % columns == 0) {
                line = lay_out_line(lines, *firsts.at(n / columns), 140);
                column_width = line.getWidth() / static_cast<int>(columns);
            }
            FollowerControl& control = *follower_controls_[n];
            const auto cell = line.removeFromLeft(column_width);
            lay_out_control(cell, control.label, control.slider, control.modulated);
            if (control.setting == engine::FollowerSetting::delay) {
                // Synced, a note value in place of the time.
                control.slider.setVisible(!synced);
                follower_delay_note_.setVisible(synced);
                follower_delay_note_.setBounds(cell.withTrimmedLeft(label_width));
            }
        }
        line.removeFromLeft(row_gap);
        const int width = line.getWidth();
        follower_scale_.setBounds(line.removeFromLeft(width * 3 / 10).withTrimmedRight(row_gap));
        follower_low_cut_.setBounds(line.removeFromLeft(width * 1 / 4).withTrimmedRight(row_gap));
        follower_high_cut_.setBounds(line.removeFromLeft(width * 1 / 4).withTrimmedRight(row_gap));
        follower_sync_.setBounds(line);
    }

    // A list as wide as its viewport, less the scroll bar, and as high as its
    // rows; its scroll position stays.
    const auto lay_out = [](juce::Viewport& view, juce::Component& list,
                            juce::Rectangle<int> bounds, std::size_t rows) {
        view.setBounds(bounds);
        list.setSize(std::max(0, bounds.getWidth() - scroll_bar_width),
                     static_cast<int>(rows) * (row_height + row_gap));
        return list.getLocalBounds();
    };
    left = lay_out(source_view_, source_list_, left, sources_.size());
    area = lay_out(amount_view_, amount_list_, area, amounts_.size());
    for (auto& row : sources_) {
        left.removeFromTop(row_gap);
        auto line = left.removeFromTop(row_height);
        auto end = line.removeFromRight(24);
        line.removeFromRight(4);
        row->map.setBounds(line.removeFromRight(56));
        line.removeFromRight(4);
        row->name.setBounds(line.removeFromLeft(130));
        line.removeFromLeft(4);
        if (row->trigger) {
            row->trigger->setBounds(line);
            row->remove->setBounds(end);
        } else if (row->value) {
            row->remove->setBounds(end);
            if (row->modulated->now.isVisible()) {
                row->modulated->now.setBounds(line.removeFromRight(curve_box_width));
            }
            row->value->setBounds(line);
            row->modulated->map.setBounds(line);
        } else if (row->remove) {
            (row->rate ? static_cast<juce::Component&>(*row->rate) : *row->cycle).setBounds(line);
            row->remove->setBounds(end);
        }
    }
    for (auto& row : amounts_) {
        area.removeFromTop(row_gap);
        auto line = area.removeFromTop(row_height);
        row->destination.setBounds(line.removeFromLeft(std::max(140, line.getWidth() / 4)));
        if (row->voices.isVisible()) {
            row->voices.setBounds(line.removeFromLeft(48));
            line.removeFromLeft(4);
        }
        if (row->lateness.isVisible()) {
            row->lateness.setBounds(line.removeFromLeft(90));
            line.removeFromLeft(4);
        }
        row->remove.setBounds(line.removeFromRight(24));
        line.removeFromRight(4);
        row->mode.setBounds(line.removeFromRight(56));
        line.removeFromRight(4);
        row->curve.setBounds(line.removeFromRight(120));
        line.removeFromRight(4);
        if (row->strength) {
            if (row->polarity.isVisible()) {
                row->polarity.setBounds(line.removeFromRight(64));
                line.removeFromRight(4);
            }
            if (row->modulated.isVisible()) {
                row->modulated.setBounds(line.removeFromRight(text_box_width));
            }
            row->strength->setBounds(line);
            row->map->setBounds(line);
        } else {
            row->minimum->setBounds(line.removeFromLeft(line.getWidth() / 2));
            row->maximum->setBounds(line);
        }
    }
}

} // namespace evenflow::app
