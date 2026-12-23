// SPDX-License-Identifier: AGPL-3.0-or-later

#include "meter_bar.hpp"

#include "parts.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace evenflow::app {

namespace {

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
    setWantsKeyboardFocus(view_.clipped);
    repaint();
}

void MeterBar::mouseDown(const juce::MouseEvent&)
{
    if (on_clear_clip) {
        on_clear_clip();
    }
}

bool MeterBar::keyPressed(const juce::KeyPress& key)
{
    if (key != juce::KeyPress::returnKey || !on_clear_clip) {
        return false;
    }
    on_clear_clip();
    return true;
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
    parts::paint_meter(g, getLocalBounds().toFloat(), view_, getHeight() > getWidth());
}

} // namespace evenflow::app
