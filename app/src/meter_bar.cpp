// SPDX-License-Identifier: AGPL-3.0-or-later

#include "meter_bar.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace evenflow::app {

namespace {

constexpr int clip_box_width = 10;
constexpr int bar_gap = 2;

// The colour of a level: green, then amber from -12 dB, red above 0 dB.
juce::Colour colour_at(double db)
{
    if (db > 0.0) {
        return juce::Colours::red;
    }
    return db > -12.0 ? juce::Colours::orange : juce::Colours::limegreen;
}

bool same(const MeterModel::Channel& a, const MeterModel::Channel& b)
{
    return a.peak_db == b.peak_db && a.hold_db == b.hold_db && a.rms_db == b.rms_db;
}

} // namespace

MeterBar::MeterBar()
{
    setTooltip("Peak and RMS level in dB; the box at the end lights above 0 dBFS (click to clear)");
}

void MeterBar::show(const MeterModel::View& view)
{
    if (same(view.left, view_.left) && same(view.right, view_.right)
        && view.clipped == view_.clipped) {
        return;
    }
    view_ = view;
    repaint();
}

void MeterBar::mouseDown(const juce::MouseEvent&)
{
    if (on_clear_clip) {
        on_clear_clip();
    }
}

std::vector<PaintedPart> MeterBar::painted_parts() const
{
    const double peak = std::max(view_.left.peak_db, view_.right.peak_db);
    return {{.role = "meter",
             .name = "Peak",
             .value = std::isfinite(peak) ? juce::String(peak, 1) + " dB" : juce::String("silent"),
             .bounds = getLocalBounds(),
             .colour = std::nullopt,
             .on = view_.clipped}};
}

void MeterBar::paint(juce::Graphics& g)
{
    auto area = getLocalBounds();
    auto clip = area.removeFromRight(clip_box_width);
    area.removeFromRight(bar_gap);
    g.setColour(view_.clipped ? juce::Colours::red : juce::Colours::darkgrey.darker());
    g.fillRect(clip);

    const auto x_of = [&area](double db) {
        return area.getX()
               + static_cast<int>(std::lround(MeterModel::fraction(db) * area.getWidth()));
    };
    const int half = (area.getHeight() - bar_gap) / 2;
    const auto draw = [&](const MeterModel::Channel& channel, juce::Rectangle<int> row) {
        g.setColour(juce::Colours::black.withAlpha(0.5f));
        g.fillRect(row);
        // The peak bar, lighter, then the RMS over it.
        const int peak_x = x_of(channel.peak_db);
        g.setColour(colour_at(channel.peak_db).withAlpha(0.45f));
        g.fillRect(row.withRight(peak_x));
        const int rms_x = x_of(channel.rms_db);
        g.setColour(colour_at(channel.rms_db));
        g.fillRect(row.withRight(rms_x));
        // The peak marker.
        if (std::isfinite(channel.hold_db)) {
            g.setColour(colour_at(channel.hold_db).brighter(0.4f));
            g.fillRect(x_of(channel.hold_db) - 1, row.getY(), 2, row.getHeight());
        }
    };
    draw(view_.left, area.removeFromTop(half));
    area.removeFromTop(bar_gap);
    draw(view_.right, area);

    // 0 dBFS, where clipping starts.
    g.setColour(juce::Colours::white.withAlpha(0.7f));
    g.fillRect(x_of(0.0), 0, 1, getHeight());
}

} // namespace evenflow::app
