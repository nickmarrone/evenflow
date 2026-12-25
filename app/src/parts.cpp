// SPDX-License-Identifier: AGPL-3.0-or-later

#include "parts.hpp"

#include "Fonts.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::app::parts {

namespace {

juce::Typeface::Ptr load(const void* data, int size)
{
    const auto face = juce::Typeface::createSystemTypefaceFor(data, static_cast<std::size_t>(size));
    jassert(face != nullptr);
    return face;
}

// Loaded once, and let go of with JUCE's own typefaces.
struct Faces final : juce::DeletedAtShutdown {
    ~Faces() override { clearSingletonInstance(); }
    juce::Typeface::Ptr regular =
        load(fonts::IBMPlexSansCondensedRegular_ttf, fonts::IBMPlexSansCondensedRegular_ttfSize);
    juce::Typeface::Ptr semi_bold =
        load(fonts::IBMPlexSansCondensedSemiBold_ttf, fonts::IBMPlexSansCondensedSemiBold_ttfSize);
    juce::Typeface::Ptr bold =
        load(fonts::IBMPlexSansCondensedBold_ttf, fonts::IBMPlexSansCondensedBold_ttfSize);
    JUCE_DECLARE_SINGLETON_SINGLETHREADED_MINIMAL_INLINE(Faces)
};

juce::Path rounded(juce::Rectangle<float> area, float corner)
{
    juce::Path path;
    path.addRoundedRectangle(area, corner);
    return path;
}

void paint_knob(juce::Graphics& g, juce::Rectangle<float> area, bool right)
{
    const float size = area.getHeight() - 4.0F;
    g.fillEllipse(juce::Rectangle<float>(size, size)
                      .withCentre({right ? area.getRight() - 2.0F - size / 2.0F
                                         : area.getX() + 2.0F + size / 2.0F,
                                   area.getCentreY()}));
}

} // namespace

juce::Colour to_juce(engine::Colour colour)
{
    return {colour.red, colour.green, colour.blue};
}

juce::Colour dim()
{
    return to_juce(look::well).withAlpha(0.6F);
}

juce::Typeface::Ptr typeface(Weight weight)
{
    const Faces& faces = *Faces::getInstance();
    switch (weight) {
    case Weight::semi_bold: return faces.semi_bold;
    case Weight::bold: return faces.bold;
    case Weight::regular: break;
    }
    return faces.regular;
}

juce::Font font(float points, Weight weight)
{
    return juce::FontOptions(typeface(weight))
        .withPointHeight(std::max(points, look::smallest_text));
}

juce::Font fixed_width_font()
{
    return juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), look::smallest_text,
                             juce::Font::plain)
        .withPointHeight(look::smallest_text);
}

float width_of(const juce::String& text, const juce::Font& font)
{
    return juce::GlyphArrangement::getStringWidth(font, text);
}

void paint_outline(juce::Graphics& g, const juce::Path& path, const look::PartStyle& style)
{
    if (!style.outline) {
        return;
    }
    g.setColour(to_juce(*style.outline));
    const juce::PathStrokeType stroke(style.line_width);
    if (style.dashed) {
        const float dashes[] = {3.0F, 3.0F};
        juce::Path dashed;
        stroke.createDashedStroke(dashed, path, dashes, 2);
        g.fillPath(dashed);
    } else {
        g.strokePath(path, stroke);
    }
}

void paint_shape(juce::Graphics& g, juce::Rectangle<float> area, const look::PartStyle& style,
                 float corner)
{
    if (style.fill) {
        g.setColour(to_juce(*style.fill));
        g.fillRoundedRectangle(area, corner);
    }
    paint_outline(g, rounded(area.reduced(style.line_width / 2.0F), corner), style);
}

void paint_hatching(juce::Graphics& g, juce::Rectangle<float> area, engine::Colour colour)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(area.getSmallestIntegerContainer());
    g.setColour(to_juce(colour));
    const float lean = (area.getHeight() + 4.0F) * 0.45F;
    // Counted from the window's left, so that the lines stand still while the
    // area's ends move.
    const float step = 5.0F;
    for (float x = std::floor((area.getX() - lean) / step) * step; x < area.getRight(); x += step) {
        g.drawLine(x, area.getBottom() + 2.0F, x + lean, area.getY() - 2.0F, 2.0F);
    }
}

void paint_warning(juce::Graphics& g, juce::Rectangle<float> area, engine::Colour colour)
{
    juce::Path triangle;
    triangle.addTriangle({area.getCentreX(), area.getY()}, area.getBottomRight(), area.getBottomLeft());
    g.setColour(to_juce(colour));
    g.fillPath(triangle);
}

void paint_menu_arrow(juce::Graphics& g, juce::Point<float> centre, engine::Colour colour)
{
    juce::Path arrow;
    arrow.startNewSubPath(centre.translated(-4.0F, -2.0F));
    arrow.lineTo(centre.translated(0.0F, 2.0F));
    arrow.lineTo(centre.translated(4.0F, -2.0F));
    g.setColour(to_juce(colour));
    g.strokePath(arrow, juce::PathStrokeType(1.6F));
}

void paint_switch(juce::Graphics& g, juce::Rectangle<float> area, const look::PartStyle& style)
{
    paint_shape(g, area, style, area.getHeight() / 2.0F);
    if (style.sign_colour) {
        g.setColour(to_juce(*style.sign_colour));
        paint_knob(g, area, style.sign == look::Sign::knob_right);
    }
}

void paint_bent_line(juce::Graphics& g, juce::Rectangle<float> area, engine::Colour colour)
{
    juce::Path path;
    path.startNewSubPath(area.getBottomLeft());
    path.lineTo(area.getX() + area.getWidth() * 0.15F, area.getBottom());
    path.cubicTo(area.getCentreX(), area.getBottom(), area.getCentreX(), area.getY(),
                 area.getRight() - area.getWidth() * 0.15F, area.getY());
    path.lineTo(area.getTopRight());
    g.setColour(to_juce(colour));
    g.strokePath(path, juce::PathStrokeType(1.8F));
}

void paint_slider(juce::Graphics& g, juce::Rectangle<float> area, const look::SliderStyle& style,
                  const SliderPicture& picture)
{
    // As if along x; one that stands is turned, its low end at the bottom.
    const bool up = picture.vertical;
    const float length = up ? area.getHeight() : area.getWidth();
    const auto at = [&](float from, float to, float thickness) {
        return up ? juce::Rectangle<float>(area.getCentreX() - thickness / 2.0F,
                                           area.getBottom() - to, thickness, to - from)
                  : juce::Rectangle<float>(area.getX() + from, area.getCentreY() - thickness / 2.0F,
                                           to - from, thickness);
    };
    const auto place = [length](double part) {
        return static_cast<float>(std::clamp(part, 0.0, 1.0)) * length;
    };
    paint_shape(g, at(0.0F, length, 4.0F), style.groove, 0.0F);
    if (style.mark) {
        const float from = place(std::min(picture.from, picture.to));
        const float to = place(std::max(picture.from, picture.to));
        if (style.hatched) {
            paint_hatching(g, at(from, to, up ? 16.0F : 12.0F), *style.mark->fill);
        } else if (style.ends) {
            g.setColour(to_juce(*style.mark->fill));
            g.fillRect(at(from, to, 4.0F));
            g.fillRect(at(from - 1.5F, from + 1.5F, 14.0F));
            g.fillRect(at(to - 1.5F, to + 1.5F, 14.0F));
        } else if (style.place) {
            const auto across = at(from - 1.0F, from + 1.0F, up ? 24.0F : 16.0F);
            constexpr std::array<float, 2> dashes{3.0F, 2.0F};
            g.setColour(to_juce(*style.mark->outline));
            g.drawDashedLine(up ? juce::Line<float>(across.getX(), across.getCentreY(),
                                                    across.getRight(), across.getCentreY())
                                : juce::Line<float>(across.getCentreX(), across.getY(),
                                                    across.getCentreX(), across.getBottom()),
                             dashes.data(), 2, style.mark->line_width);
        } else {
            paint_shape(g, at(from, to, 12.0F), *style.mark, 0.0F);
        }
    }
    if (style.handle) {
        const float start = static_cast<float>(std::clamp(picture.value, 0.0, 1.0))
                            * (length - handle_width);
        paint_shape(g, at(start, start + handle_width, up ? 24.0F : 14.0F), *style.handle, 2.0F);
        if (up && !style.handle->outline) { // a fader has a line where it stands
            const float middle = start + handle_width / 2.0F;
            g.setColour(to_juce(look::ink_on_light));
            g.fillRect(at(middle - 0.5F, middle + 0.5F, 24.0F));
        }
    }
}

void paint_meter(juce::Graphics& g, juce::Rectangle<float> area, const MeterModel::View& view,
                 bool vertical)
{
    const auto style = look::meter_style(view.clipped);
    constexpr float light = 6.0F;
    constexpr float gap = 2.0F;
    const auto lamp = vertical ? area.removeFromTop(light) : area.removeFromRight(light + 4.0F);
    if (vertical) {
        area.removeFromTop(1.0F);
    } else {
        area.removeFromRight(1.0F);
    }
    const float channel = ((vertical ? area.getWidth() : area.getHeight()) - gap) / 2.0F;
    const float length = vertical ? area.getHeight() : area.getWidth();
    for (int side = 0; side < 2; ++side) {
        const MeterModel::Channel& shown = side == 0 ? view.left : view.right;
        const float across = static_cast<float>(side) * (channel + gap);
        const auto along = [&](float from, float to) {
            return vertical ? juce::Rectangle<float>(area.getX() + across, area.getBottom() - to,
                                                     channel, to - from)
                            : juce::Rectangle<float>(area.getX() + from, area.getY() + across,
                                                     to - from, channel);
        };
        const auto place = [length](double db) {
            return static_cast<float>(MeterModel::fraction(db)) * length;
        };
        g.setColour(to_juce(style.back));
        g.fillRect(along(0.0F, length));
        // The peak, fainter than the RMS that is within it, and the marker.
        g.setColour(to_juce(look::mix(style.back, style.level, 0.55)));
        g.fillRect(along(0.0F, place(shown.peak_db)));
        g.setColour(to_juce(style.level));
        g.fillRect(along(0.0F, place(shown.rms_db)));
        if (std::isfinite(shown.hold_db)) {
            const float hold = place(shown.hold_db);
            g.setColour(to_juce(look::ink));
            g.fillRect(along(std::max(0.0F, hold - 1.5F), hold));
        }
        // 0 dBFS, where clipping starts.
        g.setColour(to_juce(look::muted));
        g.fillRect(along(place(0.0), place(0.0) + 1.0F));
    }
    paint_shape(g, lamp, style.clip_light, 0.0F);
    if (style.clip_light.sign == look::Sign::triangle) {
        paint_warning(g, lamp.withSizeKeepingCentre(6.0F, 5.0F), *style.clip_light.sign_colour);
    }
}

void paint_focus(juce::Graphics& g, juce::Rectangle<float> part)
{
    paint_shape(g, part.expanded(3.0F), look::focus_gap, 4.0F);
    paint_shape(g, part.expanded(static_cast<float>(focus_room)), look::focus, 6.0F);
}

void paint_upwards(juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                   const juce::Font& font, juce::Justification justification)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.addTransform(juce::AffineTransform::rotation(-juce::MathConstants<float>::halfPi)
                       .translated(area.getX(), area.getBottom()));
    g.setFont(font);
    g.drawText(text, juce::Rectangle<float>(area.getHeight(), area.getWidth()), justification, true);
}

} // namespace evenflow::app::parts
