// SPDX-License-Identifier: AGPL-3.0-or-later

#include "grid_overview.hpp"

#include "parts.hpp"

#include <evenflow/app/grid_columns.hpp>
#include <evenflow/app/look.hpp>

namespace evenflow::app {

namespace {

constexpr float room_for_names = 60.0F;

engine::Colour colour_of(juce::Colour colour)
{
    return {.red = colour.getRed(), .green = colour.getGreen(), .blue = colour.getBlue()};
}

} // namespace

void GridOverview::show(std::vector<Track> tracks, Span in_sight)
{
    if (tracks != tracks_ || in_sight != in_sight_) {
        tracks_ = std::move(tracks);
        in_sight_ = in_sight;
        repaint();
    }
}

juce::Rectangle<float> GridOverview::block(std::size_t track) const
{
    const auto width =
        static_cast<float>(grid_layout::overview_block_width(getWidth(), tracks_.size()));
    return {static_cast<float>(track) * width, 0.0F, width, static_cast<float>(getHeight())};
}

void GridOverview::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::well));
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        const Track& track = tracks_[n];
        const auto whole = block(n);
        const auto box = whole.reduced(1.5F, 5.0F);
        const auto own = colour_of(track.colour);
        const bool solid = track.plays && !track.waits && !track.group;
        // As a Slot: solid while it plays, dashed while something waits.
        if (track.waits) {
            parts::paint_shape(g, box, {.fill = look::ground, .outline = own, .line_width = 2.0F,
                                        .dashed = true}, 1.0F);
        } else if (solid) {
            parts::paint_shape(g, box, {.fill = own}, 1.0F);
        } else {
            parts::paint_shape(g, box, {.fill = look::ground, .outline = own,
                                        .line_width = track.group ? 1.5F : 1.0F}, 1.0F);
        }
        if (track.group) {
            g.setColour(track.colour);
            g.fillRect(box.withHeight(4.0F));
        }
        const auto writing = solid ? look::text_on(own) : look::ink;
        auto text = whole.reduced(7.0F, 0.0F);
        if (track.clips) {
            const auto ground = whole.withSizeKeepingCentre(16.0F, box.getHeight() - 2.0F);
            g.setColour(parts::to_juce(look::ground));
            g.fillRect(ground);
            parts::paint_warning(g, ground.withSizeKeepingCentre(10.0F, 9.0F), look::warning);
            continue;
        }
        const bool named = whole.getWidth() >= room_for_names;
        if (track.muted) {
            g.setColour(parts::to_juce(writing));
            g.setFont(parts::font(look::smallest_text, parts::Weight::bold));
            g.drawText("M", named ? text.removeFromRight(12.0F) : whole,
                       juce::Justification::centred, false);
        }
        if (named) {
            g.setColour(parts::to_juce(writing));
            g.setFont(parts::font(look::smallest_text, parts::Weight::semi_bold));
            g.drawText(track.name, text.withTrimmedTop(track.group ? 3.0F : 0.0F),
                       juce::Justification::centredLeft, true);
        }
    }
    if (in_sight_ && !tracks_.empty()) {
        parts::paint_shape(g, block(in_sight_->first).getUnion(block(in_sight_->second)),
                           look::selection, 3.0F);
    }
}

void GridOverview::mouseDown(const juce::MouseEvent& event)
{
    const auto track = grid_layout::overview_track_at(event.x, getWidth(), tracks_.size());
    if (track && on_click) {
        on_click(*track);
    }
}

void GridOverview::mouseDrag(const juce::MouseEvent& event)
{
    const auto track = grid_layout::overview_track_at(juce::jlimit(0, getWidth() - 1, event.x),
                                                      getWidth(), tracks_.size());
    if (track && event.mouseWasDraggedSinceMouseDown() && on_drag) {
        on_drag(*track);
    }
}

std::vector<PaintedPart> GridOverview::painted_parts() const
{
    std::vector<PaintedPart> parts;
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        const Track& track = tracks_[n];
        juce::StringArray says;
        for (const auto& [is, word] : {std::pair{track.plays, "plays"}, {track.waits, "waits"},
                                       {track.muted, "muted"}, {track.clips, "clips"}}) {
            if (is) {
                says.add(word);
            }
        }
        PaintedPart part;
        part.role = "block";
        part.name = track.name;
        part.value = says.joinIntoString(", ");
        part.bounds = block(n).toNearestInt();
        part.colour = track.colour;
        part.on = track.plays;
        part.pending = track.waits;
        // In sight.
        part.selected = !in_sight_ || (n >= in_sight_->first && n <= in_sight_->second);
        parts.push_back(part);
    }
    return parts;
}

} // namespace evenflow::app
