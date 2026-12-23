// SPDX-License-Identifier: AGPL-3.0-or-later

#include "timeline_painter.hpp"
#include "parts.hpp"
#include "slot_painter.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>

namespace evenflow::app::parts {

namespace {

constexpr float band = 17.0F; // of the name
constexpr float band_large = 28.0F;
constexpr float least_contents = 10.0F;

} // namespace

void paint_timeline_clip(juce::Graphics& g, juce::Rectangle<float> area,
                         juce::Rectangle<float> seen, const TimelineClipPicture& picture,
                         const std::function<void(juce::Rectangle<float>)>& contents)
{
    const TimelineModel::ClipView& clip = picture.clip;
    const engine::Colour own = picture.colour;
    const bool outline = !clip.active || clip.offline || clip.with_grid;
    const engine::Colour fill = clip.plays ? own
                                : outline  ? look::ground
                                           : look::mix(look::ground, own, 0.25);
    const engine::Colour line = clip.offline ? look::warning : !clip.active ? look::edge : own;
    paint_shape(g, area, {.fill = fill, .outline = line, .line_width = 1.0F},
                area.getWidth() > 6.0F ? 2.0F : 0.0F);
    const auto inside = area.reduced(1.0F).getIntersection(seen);
    if (area.getWidth() < 12.0F || inside.isEmpty()) {
        return;
    }
    const juce::Graphics::ScopedSaveState saved(g);
    g.reduceClipRegion(inside.getSmallestIntegerContainer());
    const engine::Colour ink = clip.plays ? look::text_on(own) : outline ? look::muted : look::ink;
    if ((!clip.active || clip.offline) && !clip.with_grid) {
        g.setColour(to_juce(own));
        g.fillRect(area.reduced(1.0F).withWidth(3.0F));
    }
    const float named = picture.large && area.getHeight() >= band_large + least_contents
                            ? band_large
                            : std::min(band, area.getHeight());
    if (!clip.offline && area.getHeight() >= named + least_contents) {
        g.setColour(to_juce(clip.plays       ? ink
                            : clip.with_grid ? look::field
                            : !clip.active   ? look::edge
                                             : own));
        contents(area.withTrimmedTop(named).withTrimmedBottom(3.0F).reduced(1.0F, 0.0F));
    }
    g.setColour(to_juce(ink));
    for (const float x : picture.rounds) {
        juce::Path sign;
        const float foot = area.getBottom() - 1.0F;
        sign.addTriangle(x - 4.0F, foot, x + 4.0F, foot, x, foot - 6.0F);
        g.fillPath(sign);
    }

    // The name, and before it what the clip does.
    auto text = juce::Rectangle<float>(inside.getX(), area.getY(), inside.getWidth(), named)
                    .withTrimmedLeft(6.0F)
                    .withTrimmedRight(4.0F);
    const float middle = text.getCentreY() + 0.5F;
    const bool large = named == band_large;
    const float size = large ? 11.0F : 9.0F;
    if (clip.plays) {
        paint_play_sign(g, {text.getX(), middle}, size, to_juce(ink), true);
        text.removeFromLeft(size + 4.0F);
    } else if (clip.offline) {
        paint_warning(g, {text.getX(), middle - 5.0F, 10.0F, 10.0F}, look::warning);
        text.removeFromLeft(14.0F);
    } else if (!clip.active) {
        const juce::Rectangle<float> ring(text.getX(), middle - 5.5F, 11.0F, 11.0F);
        g.drawEllipse(ring, 1.8F);
        g.drawLine(ring.getX() + 2.2F, ring.getBottom() - 2.2F, ring.getRight() - 2.2F,
                   ring.getY() + 2.2F, 1.8F);
        text.removeFromLeft(15.0F);
    }
    if (text.getWidth() > 14.0F) {
        g.setColour(to_juce(ink));
        g.setFont(font(large ? 22.0F : look::usual_text,
                       clip.plays ? Weight::semi_bold : Weight::regular));
        g.drawText(utf8(clip.name), text, juce::Justification::centredLeft, true);
    }
}

} // namespace evenflow::app::parts
