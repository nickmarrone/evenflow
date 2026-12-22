// SPDX-License-Identifier: AGPL-3.0-or-later

#include "status_area.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cstddef>

namespace evenflow::app {

namespace {
constexpr int refreshes_per_second = 10;
constexpr int margin_x = 8;
constexpr int margin_y = 4;
constexpr int place_width = 110; // for "3 to 6 of 9"
} // namespace

StatusArea::StatusArea(StatusModel& model) : model_(model)
{
    startTimerHz(refreshes_per_second);
}

StatusArea::~StatusArea()
{
    stopTimer();
}

juce::String StatusArea::text_of(const StatusModel::Entry& entry)
{
    auto text = juce::String::fromUTF8(entry.message.c_str());
    if (entry.count > 1) {
        text << " (x" << entry.count << ")";
    }
    return text;
}

std::size_t StatusArea::rows() const
{
    return static_cast<std::size_t>(std::max(1, (getHeight() - 2 * margin_y) / row_height));
}

std::size_t StatusArea::first() const
{
    const std::size_t count = model_.entries().size();
    return std::min(scrolled_, count > rows() ? count - rows() : 0);
}

juce::Rectangle<int> StatusArea::row(std::size_t n) const
{
    auto area = getLocalBounds().reduced(margin_x, margin_y);
    if (model_.entries().size() > rows()) {
        area.removeFromRight(place_width);
    }
    return area.withHeight(row_height).translated(0, static_cast<int>(n) * row_height);
}

juce::String StatusArea::place_text() const
{
    const std::size_t count = model_.entries().size();
    return juce::String(first() + 1) + " to " + juce::String(std::min(count, first() + rows()))
           + " of " + juce::String(count);
}

juce::Rectangle<int> StatusArea::place_bounds() const
{
    return row(0).withX(getWidth() - margin_x - place_width).withWidth(place_width);
}

void StatusArea::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::bar));
    g.setFont(parts::font(look::usual_text));

    const auto& entries = model_.entries();
    if (entries.empty()) {
        g.setColour(parts::to_juce(look::muted));
        g.drawText(juce::String(model_.summary()), row(0), juce::Justification::centredLeft);
        return;
    }
    const std::size_t from = first();
    const std::size_t to = std::min(entries.size(), from + rows());
    g.setColour(parts::to_juce(look::warning));
    for (std::size_t n = from; n < to; ++n) {
        g.drawText(text_of(entries[n]), row(n - from), juce::Justification::centredLeft);
    }
    if (entries.size() > rows()) {
        g.setColour(parts::to_juce(look::muted));
        g.drawText(place_text(), place_bounds(), juce::Justification::centredRight);
    }
}

std::vector<PaintedPart> StatusArea::painted_parts() const
{
    std::vector<PaintedPart> parts;
    const auto& entries = model_.entries();
    for (std::size_t n = first(); n < std::min(entries.size(), first() + rows()); ++n) {
        PaintedPart line;
        line.role = "line";
        line.name = text_of(entries[n]);
        line.value = line.name;
        line.bounds = row(n - first());
        parts.push_back(line);
    }
    if (entries.size() > rows()) {
        PaintedPart place;
        place.role = "text";
        place.name = "Place";
        place.value = place_text();
        place.bounds = place_bounds();
        parts.push_back(place);
    }
    return parts;
}

void StatusArea::mouseDown(const juce::MouseEvent& event)
{
    const auto& entries = model_.entries();
    for (std::size_t n = first(); n < std::min(entries.size(), first() + rows()); ++n) {
        if (!row(n - first()).contains(event.getPosition())) {
            continue;
        }
        const auto& entry = entries[n];
        const auto& act = entry.problem.kind == engine::ProblemKind::missing_media
                              ? on_media_clicked
                              : on_crash_clicked;
        const bool acts = entry.problem.kind == engine::ProblemKind::missing_media
                          || entry.problem.kind == engine::ProblemKind::sandbox_crash;
        if (acts && act && !event.mods.isPopupMenu()) {
            act();
            return;
        }
        // A right-click dismisses those messages too.
        model_.dismiss(entry.id);
        repaint();
        return;
    }
}

void StatusArea::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    const std::size_t now = first();
    if (wheel.deltaY < 0.0f) {
        scrolled_ = now + 1;
        scrolled_ = first();
    } else if (wheel.deltaY > 0.0f && now > 0) {
        scrolled_ = now - 1;
    }
    repaint();
}

void StatusArea::timerCallback()
{
    if (model_.revision() != drawn_revision_) {
        drawn_revision_ = model_.revision();
        // Ids only rise, and the newest message is the last.
        const auto& entries = model_.entries();
        if (!entries.empty() && entries.back().id > newest_seen_) {
            newest_seen_ = entries.back().id;
            scrolled_ = entries.size();
            scrolled_ = first();
        }
        repaint();
    }
}

} // namespace evenflow::app
