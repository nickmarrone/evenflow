// SPDX-License-Identifier: AGPL-3.0-or-later

#include "places_list.hpp"

#include "parts.hpp"
#include "place_flags.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int title_width = 37; // "Go to"
constexpr int line_step = 26;
constexpr int gap = 5;
constexpr int more_width = 58; // "and 12 more"

} // namespace

PlacesList::PlacesList(PlacesModel& model) : model_(model), keys_(*this, *this, {"place"})
{
    setTitle("Go to");
    setMouseClickGrabsKeyboardFocus(false);
    refresh();
}

bool PlacesList::refresh()
{
    auto places = model_.places();
    // They stand from the start on.
    const auto next = std::ranges::upper_bound(places, model_.position(), {},
                                               &PlacesModel::View::at);
    const auto here = next == places.begin() ? std::nullopt : std::optional(std::prev(next)->id);
    if (places == places_ && here == here_) {
        return false;
    }
    const bool others = places != places_;
    places_ = std::move(places);
    here_ = here;
    setWantsKeyboardFocus(!places_.empty()); // Tab goes past where there is nothing
    repaint();
    return others;
}

std::vector<juce::Rectangle<int>> PlacesList::laid_out(int width) const
{
    std::vector<juce::Rectangle<int>> all;
    int x = title_width;
    int y = 0;
    for (const PlacesModel::View& place : places_) {
        const int wide = std::min(place_flag::width(place), std::max(1, width - title_width));
        if (x > title_width && x + wide > width) {
            x = title_width;
            y += line_step;
        }
        all.emplace_back(x, y, wide, place_flag::height);
        x += wide + gap;
    }
    return all;
}

int PlacesList::height_for(int width, int most) const
{
    if (places_.empty() || most < place_flag::height) {
        return 0;
    }
    const int lines = 1 + (most - place_flag::height) / line_step;
    return std::min(laid_out(width).back().getBottom(),
                    (lines - 1) * line_step + place_flag::height);
}

std::vector<juce::Rectangle<int>> PlacesList::in_sight() const
{
    auto all = laid_out(getWidth());
    const std::size_t count = all.size();
    while (!all.empty() && all.back().getBottom() > getHeight()) {
        all.pop_back();
    }
    // The last line has to hold how many more there are as well.
    if (all.size() < count) {
        while (all.size() > 1 && all.back().getRight() + more_width > getWidth()) {
            all.pop_back();
        }
    }
    return all;
}

void PlacesList::paint(juce::Graphics& g)
{
    if (places_.empty()) {
        return;
    }
    g.setFont(parts::font());
    g.setColour(parts::to_juce(look::muted));
    g.drawText("Go to", 0, 0, title_width, place_flag::height, juce::Justification::centredLeft,
               false);
    const auto boxes = in_sight();
    for (std::size_t n = 0; n < boxes.size(); ++n) {
        place_flag::paint(g, boxes[n], places_[n], places_[n].id == here_);
    }
    if (boxes.size() < places_.size() && !boxes.empty()) {
        g.setFont(parts::font());
        g.setColour(parts::to_juce(look::muted));
        g.drawText("and " + juce::String(places_.size() - boxes.size()) + " more",
                   boxes.back().withX(boxes.back().getRight() + gap).withRight(getWidth()),
                   juce::Justification::centredLeft, true);
    }
}

std::vector<PaintedPart> PlacesList::painted_parts() const
{
    std::vector<PaintedPart> parts;
    const auto boxes = in_sight();
    for (std::size_t n = 0; n < boxes.size(); ++n) {
        const PlacesModel::View& place = places_[n];
        const bool here = place.id == here_;
        juce::StringArray said;
        if (here) {
            said.add("here");
        }
        if (place.stops) {
            said.add("stops here");
        }
        if (place.waits) {
            said.add("waits");
        }
        parts.push_back({.role = "place", .name = utf8(place.name),
                         .value = said.joinIntoString(", "), .bounds = boxes[n],
                         .colour = place.colour ? std::optional(juce::Colour(place.colour->red,
                                                                             place.colour->green,
                                                                             place.colour->blue))
                                                : std::nullopt,
                         .selected = here, .pending = place.waits});
    }
    return parts;
}

std::optional<juce::Rectangle<int>> PlacesList::focus_within() const
{
    return keys_.bounds();
}

std::unique_ptr<juce::AccessibilityHandler> PlacesList::createAccessibilityHandler()
{
    return handler_for_parts(*this, [this] { return keys_.told(); });
}

void PlacesList::mouseDown(const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu()) {
        return; // they are edited on the ruler
    }
    const auto boxes = in_sight();
    for (std::size_t n = 0; n < boxes.size(); ++n) {
        if (boxes[n].contains(event.getPosition())) {
            model_.go(places_[n].id);
            refresh();
            return;
        }
    }
}

bool PlacesList::keyPressed(const juce::KeyPress& key)
{
    return keys_.key_pressed(key);
}

void PlacesList::focusGained(FocusChangeType)
{
    keys_.to_selected();
}

} // namespace evenflow::app
