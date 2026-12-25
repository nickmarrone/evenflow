// SPDX-License-Identifier: AGPL-3.0-or-later

#include "source_displays.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::app {

namespace {

// The output display: how often it looks, and how much it shows.
constexpr int trace_refreshes_per_second = 30;
constexpr std::size_t trace_length = 4 * trace_refreshes_per_second;

// One cycle of a waveform, from -1 to +1, for the pictures.
double picture_of(engine::LfoWaveform waveform, double phase)
{
    using enum engine::LfoWaveform;
    switch (waveform) {
    case sine: return std::sin(phase * juce::MathConstants<double>::twoPi);
    case triangle: return phase < 0.25 ? 4.0 * phase : phase < 0.75 ? 2.0 - 4.0 * phase : 4.0 * phase - 4.0;
    case ramp_up: return 2.0 * phase - 1.0;
    case ramp_down: return 1.0 - 2.0 * phase;
    case square: return phase < 0.5 ? 1.0 : -1.0;
    case random: break;
    }
    constexpr std::array steps{-0.2, 0.7, -0.9, 0.3};
    return steps[std::min(static_cast<std::size_t>(phase * 4.0), steps.size() - 1)];
}

} // namespace

OutputTrace::OutputTrace(ModulationModel& model)
    : model_(model)
{
    setTitle("Output");
    setInterceptsMouseClicks(false, false);
}

OutputTrace::~OutputTrace()
{
    stopTimer();
}

void OutputTrace::follow(std::optional<engine::ModulatorId> modulator,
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

void OutputTrace::timerCallback()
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

void OutputTrace::paint(juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(parts::to_juce(look::well));
    g.fillRoundedRectangle(area, 3.0f);
    g.setColour(parts::to_juce(look::line));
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

StepDisplay::StepDisplay()
{
    setTitle("Steps");
    setTooltip("Steps: drag across them to draw, click one to type its value below");
    setWantsKeyboardFocus(true);
    setMouseClickGrabsKeyboardFocus(false);
}

void StepDisplay::show(const engine::StepSequencer& sequencer, int picked)
{
    if (sequencer.steps == steps_ && sequencer.count == count_ && picked == picked_) {
        return;
    }
    steps_ = sequencer.steps;
    count_ = sequencer.count;
    picked_ = picked;
    repaint();
}

juce::Rectangle<int> StepDisplay::bounds_of(int step) const
{
    const auto area = getLocalBounds().reduced(1);
    const int left = area.getX() + area.getWidth() * step / count_;
    const int right = area.getX() + area.getWidth() * (step + 1) / count_;
    return {left, area.getY(), right - left, area.getHeight()};
}

int StepDisplay::step_at(float x) const
{
    const auto area = getLocalBounds().reduced(1).toFloat();
    const float place = (x - area.getX()) / std::max(1.0f, area.getWidth());
    return std::clamp(static_cast<int>(std::floor(place * static_cast<float>(count_))), 0,
                      count_ - 1);
}

double StepDisplay::value_at(float y) const
{
    // +100 % at the top, -100 % at the bottom.
    const auto area = getLocalBounds().reduced(1).toFloat();
    const auto up =
        static_cast<double>((area.getCentreY() - y) / std::max(1.0f, area.getHeight() / 2.0f));
    return std::clamp(std::round(up * 100.0), -100.0, 100.0);
}

void StepDisplay::paint(juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(parts::to_juce(look::well));
    g.fillRoundedRectangle(area, 3.0f);
    const float centre = area.getCentreY();
    for (int step = 0; step < count_; ++step) {
        const auto cell = bounds_of(step).toFloat().reduced(count_ > 32 ? 0.5f : 1.0f, 2.0f);
        const auto value = static_cast<float>(steps_[static_cast<std::size_t>(step)]);
        const float top = centre - value * cell.getHeight() / 2.0f;
        g.setColour(step == picked_ ? parts::to_juce(look::ink)
                                   : parts::to_juce(look::source_colour(look::Source::sequencer)));
        g.fillRect(juce::Rectangle<float>::leftTopRightBottom(
            cell.getX(), std::min(top, centre), cell.getRight(), std::max(top, centre) + 1.0f));
    }
    g.setColour(parts::to_juce(look::line));
    g.drawHorizontalLine(static_cast<int>(centre), area.getX(), area.getRight());
}

void StepDisplay::mouseDown(const juce::MouseEvent& event)
{
    // A click picks the step; a stroke, once the mouse moves, draws from there.
    gesture_ = Gesture::start();
    last_ = event.position;
    if (on_pick) {
        on_pick(step_at(event.position.x));
    }
}

void StepDisplay::mouseDrag(const juce::MouseEvent& event)
{
    draw_to(event.position);
}

void StepDisplay::mouseUp(const juce::MouseEvent&)
{
    gesture_ = {};
    last_.reset();
}

void StepDisplay::draw_to(juce::Point<float> at)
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

std::vector<PaintedPart> StepDisplay::painted_parts() const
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

bool StepDisplay::keyPressed(const juce::KeyPress& key)
{
    const auto way = arrow_of(key);
    const auto mods = key.getModifiers();
    if (!way || mods.isCommandDown() || mods.isAltDown()) {
        return false;
    }
    key_mouse::keys_went();
    if (way->x != 0 && on_pick) {
        on_pick(std::clamp(picked_ + way->x, 0, count_ - 1));
    }
    if (way->y != 0 && on_draw) {
        const double value = std::round(steps_[static_cast<std::size_t>(picked_)] * 100.0)
                             - way->y * (mods.isShiftDown() ? 10.0 : 1.0);
        on_draw(picked_, std::clamp(value, -100.0, 100.0), Gesture::start());
    }
    if (auto* const handler = getAccessibilityHandler()) {
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
    }
    return true;
}

std::optional<juce::Rectangle<int>> StepDisplay::focus_within() const
{
    return bounds_of(picked_);
}

std::unique_ptr<juce::AccessibilityHandler> StepDisplay::createAccessibilityHandler()
{
    return handler_for_parts(*this, [this] {
        const auto parts = painted_parts();
        const PaintedPart& step = parts.at(static_cast<std::size_t>(picked_));
        return step.name + ": " + step.value;
    });
}

// ---- EnvelopeShape ------------------------------------------------------------------

EnvelopeShape::EnvelopeShape()
{
    setTitle("Envelope");
    setInterceptsMouseClicks(false, false);
}

void EnvelopeShape::show(const engine::Envelope& envelope, std::optional<double> output, bool on)
{
    if (envelope == envelope_ && output == output_ && on == on_) {
        return;
    }
    envelope_ = envelope;
    output_ = output;
    on_ = on;
    if (output_) {
        setDescription(juce::String(*output_, 2));
    }
    repaint();
}

void EnvelopeShape::paint(juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour(parts::to_juce(look::well));
    g.fillRoundedRectangle(area, 3.0F);
    const auto inside = area.reduced(8.0F, 12.0F);
    // Each stage as wide as it is long, on a scale that also shows short ones; the
    // sustain level lasts as long as a note, which is not known, so a part of its own.
    using Mode = engine::EnvelopeMode;
    const Mode mode = envelope_.mode;
    const bool all_stages = mode == Mode::dahdsr;
    const bool decays = all_stages || mode == Mode::adsr || mode == Mode::ad;
    const bool releases = mode != Mode::ad;
    const bool sustains = releases && mode != Mode::ar;
    const double level = !decays ? 1.0 : sustains ? envelope_.sustain : 0.0;
    const std::array times{all_stages ? envelope_.delay_s : 0.0, envelope_.attack_s,
                           all_stages ? envelope_.hold_s : 0.0, decays ? envelope_.decay_s : 0.0,
                           releases ? envelope_.release_s : 0.0};
    std::array<double, times.size()> widths{};
    double all = 0.0;
    for (std::size_t n = 0; n < times.size(); ++n) {
        widths[n] = std::sqrt(times[n]);
        all += widths[n];
    }
    const double sustained = sustains ? std::max(0.25 * all, 0.05) : 0.0;
    const double scale = static_cast<double>(inside.getWidth()) / std::max(all + sustained, 1.0e-6);
    float x = inside.getX();
    const auto y_of = [&inside](double at) {
        return inside.getBottom() - static_cast<float>(at) * inside.getHeight();
    };
    juce::Path path;
    std::vector<juce::Point<float>> corners;
    path.startNewSubPath(x, y_of(0.0));
    const auto stage = [&](double width, double from, double to, double curve, bool corner) {
        const float start = x;
        const auto wide = static_cast<float>(width * scale);
        constexpr int parts_of_it = 16;
        for (int n = 1; n <= parts_of_it; ++n) {
            const double part = static_cast<double>(n) / parts_of_it;
            // Above 0 it goes most of its way early (ENV-3).
            const double gone = std::pow(part, std::exp2(-3.0 * curve));
            path.lineTo(start + static_cast<float>(part) * wide, y_of(from + (to - from) * gone));
        }
        x += wide;
        if (corner) {
            corners.emplace_back(x, y_of(to));
        }
    };
    stage(widths[0], 0.0, 0.0, 0.0, false);
    stage(widths[1], 0.0, 1.0, envelope_.attack_curve, true);
    stage(widths[2], 1.0, 1.0, 0.0, false);
    if (decays) {
        stage(widths[3], 1.0, level, envelope_.decay_curve, sustains);
    }
    if (sustains) {
        stage(sustained, level, level, 0.0, true);
    }
    if (releases) {
        stage(widths[4], level, 0.0, envelope_.release_curve, false);
    }
    const juce::Colour colour =
        parts::to_juce(on_ ? look::source_colour(look::Source::envelope) : look::muted);
    g.setColour(colour);
    g.strokePath(path, juce::PathStrokeType(1.5F));
    g.setColour(parts::to_juce(look::ink));
    for (const auto& corner : corners) {
        g.fillEllipse(juce::Rectangle<float>(7.0F, 7.0F).withCentre(corner));
    }
    if (output_) {
        g.setColour(colour);
        g.fillRect(juce::Rectangle<float>(5.0F, 2.0F)
                       .withCentre({area.getRight() - 4.0F, y_of(std::clamp(*output_, 0.0, 1.0))}));
    }
}

// ---- LfoShape -----------------------------------------------------------------------

LfoShape::LfoShape()
{
    setTitle("LFO");
    setInterceptsMouseClicks(false, false);
}

void LfoShape::show(const engine::Modulator& module, std::optional<double> output, bool on)
{
    const auto& lfo = std::get<engine::Lfo>(module.kind);
    if (lfo == lfo_ && static_cast<std::uint64_t>(module.id) == seed_ && module.level == level_ && module.bias == bias_
        && output == output_ && on == on_) {
        return;
    }
    lfo_ = lfo;
    seed_ = static_cast<std::uint64_t>(module.id);
    level_ = module.level;
    bias_ = module.bias;
    output_ = output;
    on_ = on;
    if (output_) {
        setDescription(juce::String(*output_, 2));
    }
    repaint();
}

void LfoShape::paint(juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour(parts::to_juce(look::well));
    g.fillRoundedRectangle(area, 3.0F);
    const auto inside = area.reduced(8.0F, 8.0F);
    g.setColour(parts::to_juce(look::edge));
    g.fillRect(juce::Rectangle<float>(inside.getWidth(), 1.0F).withCentre(inside.getCentre()));
    const auto y_of = [&inside](double volts) {
        return inside.getCentreY()
               - static_cast<float>(std::clamp(volts, -1.0, 1.0)) * inside.getHeight() / 2.0F;
    };
    constexpr double cycles = 2.0;
    const int points = std::max(2, juce::roundToInt(inside.getWidth()));
    juce::Path path;
    for (int n = 0; n < points; ++n) {
        const double at = cycles * n / points + lfo_.phase_degrees / 360.0;
        const double cycle = std::floor(at);
        const double output =
            engine::lfo_output(lfo_, at - cycle, static_cast<std::uint64_t>(cycle), seed_)
                * level_ + bias_;
        const float x = inside.getX() + static_cast<float>(n);
        if (n == 0) {
            path.startNewSubPath(x, y_of(output));
        } else {
            path.lineTo(x, y_of(output));
        }
    }
    g.setColour(parts::to_juce(on_ ? look::source_colour(look::Source::lfo) : look::muted));
    g.strokePath(path, juce::PathStrokeType(1.5F));
    if (output_) {
        g.fillRect(juce::Rectangle<float>(5.0F, 2.0F)
                       .withCentre({area.getRight() - 4.0F, y_of(*output_)}));
    }
}

// ---- WaveformPicker -----------------------------------------------------------------

class WaveformPicker::Choice final : public juce::Button {
public:
    explicit Choice(engine::LfoWaveform shown)
        : juce::Button(ModulationModel::waveform_name(shown)), waveform(shown)
    {
        setTitle(ModulationModel::waveform_name(shown));
        setTooltip("Waveform: " + juce::String(ModulationModel::waveform_name(shown)));
        setToggleable(true);
        keep_focus_away(*this);
    }
    const engine::LfoWaveform waveform;

private:
    void paintButton(juce::Graphics& g, bool, bool) override
    {
        const auto style = look::button(getToggleState());
        parts::paint_shape(g, getLocalBounds().toFloat(), style);
        const auto area = getLocalBounds().toFloat().withSizeKeepingCentre(18.0F, 12.0F);
        juce::Path path;
        constexpr int points = 48;
        for (int n = 0; n <= points; ++n) {
            const double phase = static_cast<double>(n) / points;
            const float x = area.getX() + static_cast<float>(phase) * area.getWidth();
            const float y = area.getCentreY()
                            - static_cast<float>(picture_of(waveform, std::min(phase, 0.999)))
                                  * area.getHeight() / 2.0F;
            if (n > 0) {
                path.lineTo(x, y);
                continue;
            }
            // With the jump from one cycle to the next, at its start or its end.
            path.startNewSubPath(x, y);
            if (waveform == engine::LfoWaveform::ramp_down
                || waveform == engine::LfoWaveform::square) {
                path.clear();
                path.startNewSubPath(x, area.getBottom());
                path.lineTo(x, y);
            }
        }
        if (waveform == engine::LfoWaveform::ramp_up) {
            path.lineTo(area.getBottomRight());
        } else if (waveform == engine::LfoWaveform::square) {
            path.lineTo(area.getTopRight());
        }
        g.setColour(parts::to_juce(style.text.value_or(look::ink)));
        g.strokePath(path, juce::PathStrokeType(1.5F));
    }
};

WaveformPicker::WaveformPicker()
{
    setTitle("Waveform");
    for (const auto& word : engine::lfo_waveform_words) {
        Choice& choice = *choices_.emplace_back(std::make_unique<Choice>(word.value));
        choice.onClick = [this, waveform = word.value] {
            if (on_pick) {
                on_pick(waveform);
            }
        };
        addAndMakeVisible(choice);
    }
}

WaveformPicker::~WaveformPicker() = default;

void WaveformPicker::show(engine::LfoWaveform waveform)
{
    for (const auto& choice : choices_) {
        choice->setToggleState(choice->waveform == waveform, juce::dontSendNotification);
    }
}

void WaveformPicker::resized()
{
    auto area = getLocalBounds();
    const int width = (area.getWidth() + 4) / static_cast<int>(choices_.size());
    for (const auto& choice : choices_) {
        choice->setBounds(area.removeFromLeft(width).withTrimmedRight(4));
    }
}

} // namespace evenflow::app
