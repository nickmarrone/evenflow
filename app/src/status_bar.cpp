// SPDX-License-Identifier: AGPL-3.0-or-later

#include "status_bar.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/app/status_text.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 10;
constexpr int gap = 16;
constexpr int caption_gap = 5;

int width_of(const juce::String& text, parts::Weight weight = parts::Weight::regular)
{
    return static_cast<int>(
        std::ceil(parts::width_of(text, parts::font(look::usual_text, weight))));
}

// Shows it whole when the pointer rests on it, should it not fit.
void show(juce::Label& label, const juce::String& text)
{
    if (label.getText() != text) {
        label.setText(text, juce::dontSendNotification);
        label.setTooltip(text);
    }
}

} // namespace

// ---- The parts -------------------------------------------------------------------

StatusBar::Figure::Figure(const juce::String& caption, const juce::String& title,
                          const juce::String& tooltip)
    : caption_(caption)
{
    setTitle(title);
    setTooltip(tooltip);
}

void StatusBar::Figure::show(const juce::String& value)
{
    setText(value, juce::dontSendNotification);
}

int StatusBar::Figure::wanted_width() const
{
    return caption_.isEmpty()
               ? width_of(getText())
               : width_of(caption_) + caption_gap + width_of(getText(), parts::Weight::semi_bold);
}

void StatusBar::Figure::paint(juce::Graphics& g)
{
    auto area = getLocalBounds();
    g.setColour(parts::to_juce(look::muted));
    g.setFont(parts::font());
    if (!caption_.isEmpty()) {
        g.drawText(caption_, area.removeFromLeft(width_of(caption_) + caption_gap),
                   juce::Justification::centredLeft, false);
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    }
    g.drawText(getText(), area, juce::Justification::centredLeft, true);
}

void StatusBar::ProblemsButton::show(std::size_t count)
{
    if (count == count_) {
        return;
    }
    count_ = count;
    setEnabled(count != 0);
    repaint();
}

juce::String StatusBar::ProblemsButton::words() const
{
    return count_ == 0   ? juce::String("No problems")
           : count_ == 1 ? juce::String("1 problem")
                         : juce::String(count_) + " problems";
}

int StatusBar::ProblemsButton::wanted_width() const
{
    return width_of(words(), parts::Weight::semi_bold) + 32;
}

void StatusBar::ProblemsButton::paintButton(juce::Graphics& g, bool over, bool down)
{
    if (count_ == 0) {
        g.setColour(parts::to_juce(look::muted));
        g.setFont(parts::font());
        g.drawText(words(), getLocalBounds(), juce::Justification::centredLeft, false);
        return;
    }
    const auto area = getLocalBounds().toFloat();
    look::PartStyle style{.fill = look::warning};
    if (over || down) {
        style.outline = look::ink;
        style.line_width = 2.0F;
    }
    parts::paint_shape(g, area, style);
    parts::paint_warning(g, {7.0F, area.getCentreY() - 6.0F, 12.0F, 12.0F}, look::ink_on_light);
    g.setColour(parts::to_juce(look::ink_on_light));
    g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    g.drawText(words(), getLocalBounds().withTrimmedLeft(24), juce::Justification::centredLeft,
               false);
}

// ---- The bar ---------------------------------------------------------------------

StatusBar::StatusBar(engine::Engine& engine, ProjectSession& session, StatusModel& model)
    : engine_(engine), session_(session), model_(model)
{
    problems_.setTooltip("Opens the list of the problems");
    problems_.setEnabled(false);
    problems_.onClick = [this] {
        if (on_problems) {
            on_problems();
        }
    };
    settings_.onClick = [this] {
        if (on_settings) {
            on_settings();
        }
    };
    worst_.setTitle("Worst problem");
    worst_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    worst_.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
    worst_.setMinimumHorizontalScale(1.0F);
    message_.setTitle("Message");
    message_.setMinimumHorizontalScale(1.0F);
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &problems_, &worst_, &message_, &disk_, &clock_, &dropouts_, &cpu_, &saved_, &audio_,
             &settings_}) {
        addAndMakeVisible(part);
    }
    addChildComponent(action_);
    refresh();
    startTimerHz(refreshes_per_second);
    set_refresh_ms(*this, 1000 / refreshes_per_second);
}

StatusBar::~StatusBar()
{
    stopTimer();
}

void StatusBar::show_message(const std::string& message)
{
    action_offered_ = {};
    action_.setVisible(false);
    show(message_, utf8(message));
    resized();
}

void StatusBar::show_message(const std::string& message, const juce::String& action,
                             std::function<void()> act, std::function<bool()> offered)
{
    show_message(message);
    action_.setButtonText(action);
    action_.onClick = [act = std::move(act)] { act(); };
    action_offered_ = std::move(offered);
    action_.setVisible(action_offered_());
    resized();
}

void StatusBar::show_audio(const juce::String& audio)
{
    audio_.show(audio);
    resized();
}

void StatusBar::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::bar));
    g.setColour(parts::to_juce(look::line));
    g.fillRect(0, 0, getWidth(), 1);
}

void StatusBar::resized()
{
    auto area = getLocalBounds().withTrimmedTop(1).reduced(8, 2);
    settings_.setBounds(area.removeFromRight(width_of(settings_.getButtonText()) + 20));
    // The name of a sound card can be long.
    const int widest_audio = std::max(200, getWidth() / 5);
    for (Figure* const figure : {&audio_, &saved_, &cpu_, &dropouts_, &clock_, &disk_}) {
        if (figure == &disk_ && !disk_.isVisible()) {
            continue;
        }
        area.removeFromRight(gap);
        const int wanted = figure->wanted_width() + 1;
        figure->setBounds(area.removeFromRight(figure == &audio_ ? std::min(wanted, widest_audio)
                                                                 : wanted));
    }
    area.removeFromRight(gap);
    problems_.setBounds(area.removeFromLeft(problems_.wanted_width()));
    area.removeFromLeft(4);
    // Each has what the other leaves, and at least half.
    const auto wanted = [](const juce::Label& label, parts::Weight weight) {
        return label.getText().isEmpty() ? 0 : width_of(label.getText(), weight) + 12;
    };
    const int problem = wanted(worst_, parts::Weight::semi_bold);
    const int message = wanted(message_, parts::Weight::regular);
    const int half = area.getWidth() / 2;
    worst_.setBounds(area.removeFromLeft(
        std::min(problem, std::max(half, area.getWidth() - message))));
    if (action_.isVisible()) {
        const int button = width_of(action_.getButtonText()) + 20;
        message_.setBounds(area.removeFromLeft(std::min(message, area.getWidth() - button)));
        action_.setBounds(area.removeFromLeft(button));
    } else {
        message_.setBounds(area);
    }
}

void StatusBar::timerCallback()
{
    refresh();
}

void StatusBar::refresh()
{
    const auto problems = model_.worst_first();
    problems_.show(problems.size());
    juce::String worst;
    if (!problems.empty()) {
        const auto words = StatusModel::worded(problems.front());
        worst = utf8(words.title);
        if (!words.detail.empty()) {
            worst << ": " << utf8(words.detail);
        }
    }
    show(worst_, worst);
    const auto left = session_.recorder().seconds_left();
    disk_.setVisible(left.has_value());
    if (left) {
        disk_.show(*left < 60.0 ? juce::String("under 1 min left")
                                : juce::String(static_cast<int>(*left / 60.0)) + " min left");
    }
    clock_.show(clock_sent_text(engine_.sends_clock(), engine_.transport().state().playing));
    dropouts_.show(juce::String(model_.dropouts()));
    cpu_.show(juce::String(juce::roundToInt(engine_.performance().cpu_load() * 100.0)) + "%");
    saved_.show(saved_text(session_.saved_ago()));
    if (action_.isVisible() && !action_offered_()) {
        action_.setVisible(false);
    }
    resized();
}

} // namespace evenflow::app
