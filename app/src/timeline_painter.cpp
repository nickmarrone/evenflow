// SPDX-License-Identifier: AGPL-3.0-or-later

#include "timeline_painter.hpp"
#include "frozen_parts.hpp"
#include "parts.hpp"
#include "slot_painter.hpp"
#include "track_text.hpp"

#include <evenflow/engine/lfo.hpp>

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::app::parts {

namespace {

constexpr float band = 17.0F; // of the name
constexpr float band_large = 28.0F;
constexpr float least_contents = 10.0F;

} // namespace

namespace {

// A line along `level`, from 0 to 1 over `from` to `to` points, in `area`.
void paint_level(juce::Graphics& g, juce::Rectangle<float> area, float from, float to,
                 const std::function<double(double)>& level)
{
    if (to - from < 1.0F) {
        return;
    }
    juce::Path line;
    constexpr int steps = 24;
    for (int n = 0; n <= steps; ++n) {
        const float along = static_cast<float>(n) / steps;
        const juce::Point<float> at(from + along * (to - from),
                                    area.getBottom()
                                        - static_cast<float>(level(static_cast<double>(along))) * area.getHeight());
        n == 0 ? line.startNewSubPath(at) : line.lineTo(at);
    }
    g.strokePath(line, juce::PathStrokeType(1.5F));
}

// The fades of a clip (TED-11), and where it gives way to the one beside it (TED-13): there
// both are drawn, each clip having its half.
void paint_fades(juce::Graphics& g, juce::Rectangle<float> area, const TimelineClipPicture& picture)
{
    const TimelineModel::ClipView& clip = picture.clip;
    const auto wide = [&](double ticks) { return static_cast<float>(ticks * picture.per_tick); };
    const auto cross = [&](float cut, const TimelineModel::ClipView::Crossfade& crossfade) {
        const float reach = wide(static_cast<double>(crossfade.reach));
        const auto rise = [&crossfade](double along) {
            return crossfade.equal_power ? std::sin(along * std::numbers::pi / 2.0) : along;
        };
        paint_level(g, area, cut - reach, cut + reach, rise);
        paint_level(g, area, cut - reach, cut + reach,
                    [&rise](double along) { return rise(1.0 - along); });
    };
    if (clip.crossfade_in) {
        cross(area.getX(), *clip.crossfade_in);
    } else if (clip.fade_in.ticks > 0.0) {
        paint_level(g, area, area.getX(), area.getX() + wide(clip.fade_in.ticks),
                    [bend = engine::Bend(clip.fade_in.curve)](double along) {
                        return bend.of(along);
                    });
    }
    if (clip.crossfade_out) {
        cross(area.getRight(), *clip.crossfade_out);
    } else if (clip.fade_out.ticks > 0.0) {
        paint_level(g, area, area.getRight() - wide(clip.fade_out.ticks), area.getRight(),
                    [bend = engine::Bend(clip.fade_out.curve)](double along) {
                        return bend.of(1.0 - along);
                    });
    }
}

} // namespace

void paint_clip_contents(juce::Graphics& g, juce::Rectangle<float> area,
                         const TimelineModel& model, const TimelineModel::ClipView& clip,
                         const timeline_layout::Sight& sight)
{
    const auto shown = g.getClipBounds().getIntersection(area.getSmallestIntegerContainer());
    if (shown.isEmpty()) {
        return;
    }
    juce::RectangleList<float> marks;
    const double from = sight.tick_at(shown.getX());
    const double to = sight.tick_at(shown.getRight());
    if (clip.midi) {
        const float thick = std::min(3.0F, area.getHeight() / 6.0F);
        for (const auto& note : model.notes(clip.id, static_cast<engine::Tick>(from),
                                            static_cast<engine::Tick>(to) + 1)) {
            const auto x = static_cast<float>(sight.x_of(static_cast<double>(note.start)));
            const auto end = static_cast<float>(sight.x_of(static_cast<double>(note.end)));
            marks.addWithoutMerging(
                {x + 1.0F,
                 area.getY() + static_cast<float>(1.0 - note.pitch) * (area.getHeight() - thick),
                 std::max(end - x - 1.0F, 1.0F), thick});
        }
    } else {
        const auto peaks = model.sound(clip.id, from, sight.ticks_in(1.0),
                                       static_cast<std::size_t>(shown.getWidth()));
        const float half = area.getHeight() / 2.0F;
        for (std::size_t n = 0; n < peaks.size(); ++n) {
            const float up = std::clamp(peaks[n].max, 0.0F, 1.0F) * half;
            const float down = std::clamp(-peaks[n].min, 0.0F, 1.0F) * half;
            marks.addWithoutMerging({static_cast<float>(shown.getX()) + static_cast<float>(n),
                                     area.getCentreY() - std::max(up, 0.5F), 1.0F,
                                     std::max(up, 0.5F) + std::max(down, 0.5F)});
        }
    }
    g.fillRectList(marks);
}

void paint_gap(juce::Graphics& g, juce::Point<float> foot)
{
    juce::Path sign;
    sign.addTriangle(foot.translated(-5.5F, -1.0F), foot.translated(5.5F, -1.0F),
                     foot.translated(0.0F, -11.0F));
    g.setColour(to_juce(look::ground));
    g.strokePath(sign, juce::PathStrokeType(2.0F));
    g.setColour(to_juce(look::warning));
    g.fillPath(sign);
}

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
    paint_fades(g, area.withTrimmedTop(area.getHeight() >= named + least_contents ? named : 1.0F)
                       .withTrimmedBottom(1.0F),
                picture);
    for (const float x : picture.rounds) {
        juce::Path sign;
        const float foot = area.getBottom() - 1.0F;
        sign.addTriangle(x - 4.0F, foot, x + 4.0F, foot, x, foot - 6.0F);
        g.fillPath(sign);
    }

    for (const float x : picture.gaps) {
        paint_gap(g, {x, area.getBottom()});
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
    if (clip.frozen && text.getWidth() > 28.0F) {
        g.setColour(to_juce(ink));
        paint_frozen_sign(g, {text.getRight() - 6.0F, middle});
        text.removeFromRight(14.0F);
    }
    if (clip.reversed && text.getWidth() > 14.0F) {
        g.setColour(to_juce(ink));
        paint_reversed_sign(g, {text.getX(), middle});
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
