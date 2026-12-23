// SPDX-License-Identifier: AGPL-3.0-or-later

#include "sounding_list.hpp"

#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>

namespace evenflow::app {

namespace {

constexpr int title_height = 30;
constexpr int row_height = 35;
constexpr int row_step = 38;
constexpr int more_height = 20;
constexpr int button_width = 58;
constexpr int inset = 7;

juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str());
}

} // namespace

SoundingList::SoundingList(PerformModel& model) : model_(model) {}

SoundingList::~SoundingList() = default;

void SoundingList::refresh()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const double seconds = last_ms_ > 0.0 ? (now - last_ms_) / 1000.0 : 0.0;
    last_ms_ = now;
    auto still = model_.still_sounding(seconds);
    if (still == shown_) {
        return;
    }
    shown_ = std::move(still);
    // A button stays where it is under the pointer, and clears what its row says now.
    while (clear_.size() < shown_.size()) {
        auto button = std::make_unique<juce::TextButton>("Clear");
        button->setTooltip("Ends this sound; a frozen Device is let go too");
        button->setMouseClickGrabsKeyboardFocus(false);
        button->onClick = [this, at = clear_.size()] {
            if (at < shown_.size()) {
                const std::string message = model_.clear(shown_[at]);
                if (on_message) {
                    on_message(message);
                }
            }
        };
        addChildComponent(*button);
        clear_.push_back(std::move(button));
    }
    resized();
    repaint();
}

std::size_t SoundingList::room() const
{
    const auto rows = [](int height) {
        return static_cast<std::size_t>(std::max(0, (height + row_step - row_height) / row_step));
    };
    const int height = getHeight() - title_height;
    return shown_.size() <= rows(height) ? shown_.size() : rows(height - more_height);
}

juce::Rectangle<int> SoundingList::row(std::size_t at) const
{
    return {0, title_height + static_cast<int>(at) * row_step, getWidth(), row_height};
}

void SoundingList::resized()
{
    for (std::size_t n = 0; n < clear_.size(); ++n) {
        clear_[n]->setVisible(n < room());
        if (n < shown_.size()) {
            const PerformModel::Still& still = shown_[n];
            clear_[n]->setTitle("Clear sound of " + utf8(still.name)
                                + (still.device == engine::DeviceId{} ? juce::String()
                                                                      : ": " + utf8(still.what)));
            clear_[n]->setBounds(row(n).removeFromRight(button_width + 4)
                                     .withSizeKeepingCentre(button_width - 4, 27));
        }
    }
}

void SoundingList::paint(juce::Graphics& g)
{
    g.setColour(parts::to_juce(look::line));
    g.fillRect(0, 0, getWidth(), 1);
    g.setColour(parts::to_juce(look::ink));
    g.setFont(parts::font(16.0F, parts::Weight::semi_bold));
    g.drawText("Still sounding", getLocalBounds().withHeight(title_height).withTrimmedLeft(inset),
               juce::Justification::centredLeft, true);
    for (std::size_t n = 0; n < room(); ++n) {
        const PerformModel::Still& still = shown_[n];
        auto area = row(n);
        g.setColour(parts::to_juce(look::panel));
        g.fillRoundedRectangle(area.toFloat(), 2.0F);
        area = area.withTrimmedLeft(inset).withTrimmedRight(button_width + 10).reduced(0, 1);
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font(15.0F, parts::Weight::semi_bold));
        g.drawText(utf8(still.name), area.removeFromTop(17), juce::Justification::centredLeft, true);
        if (still.grows) {
            parts::paint_warning(g,
                                 area.removeFromLeft(10).withSizeKeepingCentre(10, 10).toFloat(),
                                 look::warning);
            area.removeFromLeft(5);
        }
        g.setColour(parts::to_juce(still.grows ? look::warning : look::ink));
        g.setFont(parts::font());
        g.drawText(utf8(still.what), area, juce::Justification::centredLeft, true);
    }
    if (const std::size_t left = shown_.size() - room(); left > 0) {
        g.setColour(parts::to_juce(look::muted));
        g.setFont(parts::font());
        g.drawText("and " + juce::String(left) + " more",
                   row(room()).withHeight(more_height).withTrimmedLeft(inset),
                   juce::Justification::centredLeft, true);
    }
}

std::vector<PaintedPart> SoundingList::painted_parts() const
{
    std::vector<PaintedPart> parts;
    for (std::size_t n = 0; n < room(); ++n) {
        parts.push_back({.role = "still sounding",
                         .name = utf8(shown_[n].name),
                         .value = utf8(shown_[n].what),
                         .bounds = row(n)});
    }
    return parts;
}

} // namespace evenflow::app
