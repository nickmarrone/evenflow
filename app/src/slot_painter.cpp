// SPDX-License-Identifier: AGPL-3.0-or-later

#include "slot_painter.hpp"

#include "frozen_parts.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/app/slot_state.hpp>

#include <algorithm>

namespace evenflow::app::parts {

namespace {

void paint_dashed(juce::Graphics& g, juce::Rectangle<float> area, engine::Colour colour)
{
    paint_shape(g, area, {.outline = colour, .line_width = 2.0F, .dashed = true}, 2.0F);
}

void stroke(juce::Graphics& g, const juce::Path& path, float width)
{
    g.strokePath(path, juce::PathStrokeType(width));
}

// What pressing its left edge does, if not only launch (UI-35).
void paint_mode(juce::Graphics& g, juce::Point<float> at, engine::LaunchMode mode)
{
    juce::Path sign;
    switch (mode) {
    case engine::LaunchMode::trigger:
        return;
    case engine::LaunchMode::gate: // up while it is held
        sign.startNewSubPath(at.translated(0.0F, 8.0F));
        for (const auto& [x, y] : {std::pair{2.5F, 8.0F}, {2.5F, 1.0F}, {6.5F, 1.0F},
                                   {6.5F, 8.0F}, {9.0F, 8.0F}}) {
            sign.lineTo(at.translated(x, y));
        }
        break;
    case engine::LaunchMode::toggle: // a switch
        sign.addRoundedRectangle(at.x, at.y + 1.0F, 9.0F, 7.0F, 3.5F);
        sign.addLineSegment({at.translated(6.0F, 3.0F), at.translated(6.0F, 6.0F)}, 0.1F);
        break;
    case engine::LaunchMode::repeat:
        for (const float x : {1.0F, 4.5F, 8.0F}) {
            sign.startNewSubPath(at.translated(x, 0.0F));
            sign.lineTo(at.translated(x, 9.0F));
        }
        break;
    }
    stroke(g, sign, 1.5F);
}

void paint_next_sign(juce::Graphics& g, juce::Point<float> at)
{
    juce::Path sign;
    for (const float x : {0.0F, 5.0F}) {
        sign.startNewSubPath(at.translated(x, 1.0F));
        sign.lineTo(at.translated(x + 4.0F, 4.5F));
        sign.lineTo(at.translated(x, 8.0F));
    }
    stroke(g, sign, 1.5F);
}

void paint_selection(juce::Graphics& g, juce::Rectangle<float> area, bool on_light)
{
    // A line in the Slot and one around it: one of them shows on any colour.
    paint_shape(g, area, {.outline = on_light ? look::ink_on_light : look::ink, .line_width = 2.0F},
                2.0F);
    paint_shape(g, area.expanded(2.0F), look::selection, 3.0F);
}

// A ring with a dot: it can record, or will. Red with a white line and a disc: it does.
void paint_record(juce::Graphics& g, juce::Rectangle<float> area,
                  const GridModel::SlotView& slot, bool large)
{
    using Record = GridModel::SlotView::Record;
    const bool records = slot.record == Record::records || slot.record == Record::ends;
    if (slot.record == Record::can) {
        paint_shape(g, area, {.outline = look::edge, .line_width = 1.0F}, 2.0F);
    } else {
        look::PartStyle style{.outline = look::ink,
                              .line_width = 2.0F,
                              .dashed = slot.record != Record::records};
        if (records) {
            style.fill = look::stop_all;
        }
        paint_shape(g, area, style, 2.0F);
    }
    const auto ink = to_juce(look::ink);
    const float size = large ? 17.0F : 11.0F;
    // In Perform there is a line under it, once there is anything to say.
    const bool two_lines = large && slot.record != Record::can;
    const auto disc = juce::Rectangle<float>(size, size).withCentre(
        {area.getX() + (large ? 15.0F : 12.0F),
         two_lines ? area.getY() + 15.0F : area.getCentreY()});
    g.setColour(ink);
    if (records) {
        g.fillEllipse(disc);
    } else {
        g.drawEllipse(disc.reduced(0.75F), 1.5F);
        g.fillEllipse(disc.reduced(size * 0.32F));
    }
    auto text = area.withLeft(disc.getRight() + 5.0F).withTrimmedRight(4.0F);
    if (two_lines) {
        text = text.withHeight(30.0F);
    }
    g.setFont(font(large ? 18.0F : look::usual_text, Weight::bold));
    g.drawText(utf8(slot.record_words), text, juce::Justification::centredLeft, true);
    if (two_lines) {
        g.setFont(font(14.0F, Weight::semi_bold));
        g.drawText(utf8(slot.record_more),
                   area.withTrimmedLeft(8.0F).withTop(area.getY() + 24.0F).withHeight(16.0F),
                   juce::Justification::centredLeft, true);
    }
    if (records && slot.record_part) {
        g.fillRect(area.withTop(area.getBottom() - (large ? 4.0F : 3.0F))
                       .withWidth(area.getWidth() * static_cast<float>(*slot.record_part)));
    }
}

// Add notes: a cross on the right of the Slot, red while it adds.
void paint_add_notes(juce::Graphics& g, juce::Rectangle<float> area, bool adds)
{
    paint_shape(g, area,
                {.fill = adds ? look::stop_all : look::field,
                 .outline = adds ? look::ink : look::edge,
                 .line_width = adds ? 2.0F : 1.0F},
                2.0F);
    const float half = area.getHeight() > 30.0F ? 7.0F : 5.0F;
    const auto centre = area.getCentre();
    g.setColour(to_juce(look::ink));
    g.fillRect(juce::Rectangle<float>(2.0F * half, 2.0F).withCentre(centre));
    g.fillRect(juce::Rectangle<float>(2.0F, 2.0F * half).withCentre(centre));
}

} // namespace

void paint_play_sign(juce::Graphics& g, juce::Point<float> left, float size, juce::Colour colour,
                     bool solid)
{
    juce::Path sign;
    const float half = size * 0.55F;
    sign.addTriangle(left.translated(0.0F, -half), left.translated(0.0F, half),
                     left.translated(size, 0.0F));
    g.setColour(colour);
    if (solid) {
        g.fillPath(sign);
    } else {
        stroke(g, sign, 1.3F);
    }
}

void paint_reversed_sign(juce::Graphics& g, juce::Point<float> left)
{
    juce::Path sign;
    for (const float x : {left.x, left.x + 6.0F}) {
        sign.startNewSubPath(x + 5.0F, left.y - 5.0F);
        sign.lineTo(x, left.y);
        sign.lineTo(x + 5.0F, left.y + 5.0F);
    }
    stroke(g, sign, 1.8F);
}

void paint_slot(juce::Graphics& g, juce::Rectangle<float> area, const GridModel::SlotView& slot,
                bool group, bool selected, bool large)
{
    if (slot.adds_notes) {
        GridModel::SlotView clip = slot;
        clip.adds_notes.reset();
        const auto control = area.withLeft(area.getRight() - add_notes_width);
        paint_slot(g, area.withTrimmedRight(add_notes_width), clip, group, false, large);
        paint_add_notes(g, control, *slot.adds_notes);
        if (selected) {
            paint_selection(g, area, false);
        }
        return;
    }
    const SlotState state = slot_state(slot, group);
    const engine::Colour own = slot.colour.value_or(look::muted);
    const float middle = area.getCentreY();
    engine::Colour writing = look::ink;
    bool bold = false;
    bool strip = false; // of its colour, at the left
    switch (state) {
    case SlotState::empty:
    case SlotState::group_empty:
        if (slot.record != GridModel::SlotView::Record::no) {
            paint_record(g, area, slot, large);
            if (selected) {
                paint_selection(g, area, false);
            }
            return;
        }
        paint_shape(g, area,
                    {.outline = state == SlotState::empty ? look::edge : look::line,
                     .line_width = 1.0F},
                    2.0F);
        if (slot.stop_mark) {
            // Its left edge stops the track (GRID-40).
            g.setColour(to_juce(look::edge));
            g.drawRect(juce::Rectangle<float>(area.getX() + 9.0F, middle - 3.0F, 6.0F, 6.0F), 1.0F);
        }
        if (selected) {
            paint_selection(g, area, false);
        }
        return;
    case SlotState::group:
    case SlotState::group_plays:
        paint_shape(g, area, {.outline = look::edge, .line_width = 1.0F}, 2.0F);
        bold = state == SlotState::group_plays;
        writing = bold ? look::ink : look::muted;
        if (slot.pending) {
            paint_dashed(g, area, own);
        }
        break;
    case SlotState::holds:
        paint_shape(g, area, {.fill = look::mix(look::ground, own, 0.2)}, 2.0F);
        strip = true;
        break;
    case SlotState::waits:
        paint_shape(g, area, {.fill = look::ground}, 2.0F);
        paint_dashed(g, area, own);
        bold = true;
        break;
    case SlotState::plays:
    case SlotState::stops:
        paint_shape(g, area, {.fill = own}, 2.0F);
        writing = look::text_on(own);
        bold = true;
        break;
    case SlotState::off:
    case SlotState::missing:
        paint_shape(g, area,
                    {.fill = look::ground,
                     .outline = state == SlotState::off ? look::edge : look::warning,
                     .line_width = 1.0F},
                    2.0F);
        writing = look::muted;
        strip = true;
        break;
    }
    if (strip) {
        g.setColour(to_juce(own));
        g.fillRect(area.withWidth(4.0F));
    }

    const auto ink = to_juce(writing);
    const bool in_rows = large && !group; // the name, and the signs under it
    const juce::Point<float> sign{area.getX() + (in_rows ? 10.0F : 8.0F),
                                  in_rows ? area.getBottom() - 9.0F : middle};
    switch (state) {
    case SlotState::stops:
        g.setColour(ink);
        g.fillRect(juce::Rectangle<float>(sign.x, sign.y - 4.5F, 9.0F, 9.0F));
        break;
    case SlotState::off:
        g.setColour(ink);
        g.drawEllipse(juce::Rectangle<float>(sign.x, sign.y - 5.5F, 11.0F, 11.0F), 1.8F);
        g.drawLine(sign.x + 2.2F, sign.y + 3.3F, sign.x + 8.8F, sign.y - 3.3F, 1.8F);
        break;
    case SlotState::missing:
        paint_warning(g, {sign.x, sign.y - 5.0F, 10.0F, 10.0F}, look::warning);
        break;
    default:
        paint_play_sign(g, sign, 9.0F, ink,
                        state == SlotState::plays || state == SlotState::group_plays);
        break;
    }

    if (large) {
        const juce::String soon =
            utf8(!slot.stop_left.empty() ? slot.stop_left : slot.pending_left);
        g.setColour(ink);
        g.setFont(font(group ? 18.0F : 22.0F, bold ? Weight::semi_bold : Weight::regular));
        g.drawText(utf8(slot.name),
                   group ? area.withTrimmedLeft(28.0F).withTrimmedRight(4.0F)
                         : area.withTrimmedLeft(9.0F).withTrimmedRight(4.0F).withHeight(29.0F),
                   juce::Justification::centredLeft, true);
        if (!group) {
            const auto under = juce::Rectangle<float>(sign.x + 15.0F, sign.y - 8.0F,
                                                      area.getRight() - sign.x - 20.0F, 16.0F);
            if (soon.isNotEmpty()) {
                g.setFont(font(15.0F, Weight::bold));
                g.drawText(soon, under, juce::Justification::centredLeft, false);
            } else if (slot.playing) {
                const auto track = under.withSizeKeepingCentre(under.getWidth(), 4.0F);
                g.drawRect(track, 1.0F);
                g.fillRect(track.withWidth(track.getWidth() * static_cast<float>(slot.progress)));
            }
        }
        if (selected) {
            paint_selection(g, area, (state == SlotState::plays || state == SlotState::stops)
                                         && writing == look::ink_on_light);
        }
        return;
    }

    // What waits says how long, at the right; then the small signs, and the name in between.
    g.setColour(ink);
    auto text = area.withTrimmedLeft(state == SlotState::off ? 23.0F : 21.0F).withTrimmedRight(5.0F);
    const juce::String left = utf8(!slot.stop_left.empty() ? slot.stop_left : slot.pending_left);
    if (left.isNotEmpty()) {
        const auto small = font(look::smallest_text, Weight::bold);
        g.setFont(small);
        g.drawText(left, text.removeFromRight(width_of(left, small) + 1.0F),
                   juce::Justification::centredRight, false);
        text.removeFromRight(4.0F);
    }
    if (slot.frozen && text.getWidth() > 28.0F) {
        paint_frozen_sign(g, {text.getRight() - 5.0F, middle});
        text.removeFromRight(14.0F);
    }
    if (slot.reversed && text.getWidth() > 28.0F) {
        paint_reversed_sign(g, {text.getX(), middle});
        text.removeFromLeft(15.0F);
    }
    const auto name = utf8(slot.name);
    const auto lettering = font(look::usual_text, bold ? Weight::semi_bold : Weight::regular);
    if (slot.next_action && width_of(name, lettering) + 13.0F <= text.getWidth()) {
        const auto at = text.removeFromRight(13.0F);
        paint_next_sign(g, {at.getRight() - 9.0F, middle - 5.0F});
        // How soon, where that finds room too.
        if (const auto soon = utf8(slot.next_left); soon.isNotEmpty() && left.isEmpty()) {
            const auto small = font(look::smallest_text);
            const float wide = width_of(soon, small) + 1.0F;
            if (width_of(name, lettering) + wide + 4.0F <= text.getWidth()) {
                g.setFont(small);
                g.drawText(soon, text.removeFromRight(wide), juce::Justification::centredRight,
                           false);
            }
        }
    }
    if (slot.launch_mode != engine::LaunchMode::trigger && !group) {
        const auto at = text.removeFromRight(13.0F);
        paint_mode(g, {at.getRight() - 9.0F, middle - 5.0F}, slot.launch_mode);
    }
    g.setFont(lettering);
    g.drawText(name, text, juce::Justification::centredLeft, true);

    if (slot.playing && !group) {
        // How far through the clip (UI-3).
        g.setColour(ink);
        g.fillRect(area.withTop(area.getBottom() - 3.0F)
                       .withWidth(area.getWidth() * static_cast<float>(slot.progress)));
    }
    if (selected) {
        const bool light = (state == SlotState::plays || state == SlotState::stops)
                           && writing == look::ink_on_light;
        paint_selection(g, area, light);
    }
}

void paint_scene(juce::Graphics& g, juce::Rectangle<float> area, const ScenePicture& scene,
                 bool large)
{
    paint_shape(g, area,
                {.fill = scene.colour ? look::mix(look::ground, *scene.colour, 0.3) : look::panel},
                2.0F);
    if (scene.waits) {
        paint_dashed(g, area, look::live);
    }
    if (scene.plays) {
        g.setColour(to_juce(look::live));
        g.fillRect(area.withWidth(5.0F));
    }
    const float middle = area.getCentreY();
    paint_play_sign(g, {area.getX() + 11.0F, middle}, large ? 14.0F : 10.0F,
                    to_juce(scene.plays ? look::live : look::ink), true);
    auto text = area.withTrimmedLeft(large ? 30.0F : 27.0F).withTrimmedRight(5.0F);
    const juce::String right = scene.waits && scene.left.isNotEmpty() ? scene.left : scene.time;
    const auto small =
        font(large ? 15.0F : look::smallest_text, scene.waits ? Weight::bold : Weight::regular);
    const auto lettering = font(large ? 20.0F : look::usual_text,
                                scene.plays ? Weight::semi_bold : Weight::regular);
    const float number = std::max(width_of("0", lettering), width_of(scene.number, lettering));
    g.setFont(lettering);
    g.setColour(to_juce(scene.plays ? look::ink : look::muted));
    g.drawText(scene.number, text.removeFromLeft(number + 1.0F), juce::Justification::centredLeft,
               false);
    text.removeFromLeft(6.0F);
    if (right.isNotEmpty()) {
        const float wide = std::min(width_of(right, small) + 1.0F,
                                    scene.name.isEmpty() ? text.getWidth()
                                                         : text.getWidth() * 0.6F);
        g.setFont(small);
        g.setColour(to_juce(scene.waits ? look::ink : look::muted));
        g.drawText(right, text.removeFromRight(wide), juce::Justification::centredRight, true);
        text.removeFromRight(4.0F);
    }
    g.setFont(lettering);
    g.setColour(to_juce(look::ink));
    g.drawText(scene.name, text, juce::Justification::centredLeft, true);
    if (scene.selected) {
        paint_shape(g, area.reduced(1.0F), look::selection, 2.0F);
    }
}

void paint_head(juce::Graphics& g, juce::Rectangle<float> area, const HeadPicture& head, bool large)
{
    paint_shape(g, area, {.fill = head.selected ? look::ink : look::panel}, 0.0F);
    // A line for each Group that it is in, on to the next column if that is in it too, and
    // under them its own: what belongs together is under one line (GRP-5).
    const float thick = head.groups.empty() ? 3.0F : 2.5F;
    float y = area.getY();
    for (const HeadPicture::Group& group : head.groups) {
        g.setColour(to_juce(group.colour));
        g.fillRect(area.getX(), y, area.getWidth() + (group.goes_on ? 2.0F : 0.0F), thick);
        y += thick + 1.0F;
    }
    g.setColour(to_juce(head.colour));
    g.fillRect(area.getX(), y, area.getWidth(), thick);
    g.setColour(to_juce(head.selected ? look::ink_on_light : look::ink));
    g.setFont(font(large ? 18.0F : 14.0F, Weight::semi_bold));
    g.drawText(head.name,
               area.withTrimmedLeft(static_cast<float>(std::max(7, head.room_left)))
                   .withTrimmedRight(static_cast<float>(std::max(4, head.room_right)))
                   .withTrimmedTop(6.0F),
               juce::Justification::centredLeft, true);
}

} // namespace evenflow::app::parts
