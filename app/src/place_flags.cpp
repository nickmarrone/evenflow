// SPDX-License-Identifier: AGPL-3.0-or-later

#include "place_flags.hpp"

#include "colour_menu.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

using engine::PlaceId;
using engine::Tick;

namespace {

constexpr int least_drag = 3;
constexpr int sign_room = 14; // of the square of Stop here, or the hourglass

juce::Font flag_font() { return parts::font(look::usual_text, parts::Weight::semi_bold); }

} // namespace

namespace place_flag {

int width(const PlacesModel::View& place)
{
    const int text = juce::roundToInt(parts::width_of(utf8(place.name), flag_font()));
    return 18 + text + 6 + (place.stops || place.waits ? sign_room : 0);
}

void paint(juce::Graphics& g, juce::Rectangle<int> box, const PlacesModel::View& place, bool filled)
{
    parts::paint_shape(g, box.toFloat().reduced(0.5F),
                       filled          ? look::PartStyle{.fill = look::ink}
                       : place.waits ? look::PartStyle{.fill = look::ground,
                                                       .outline = look::ink,
                                                       .line_width = 1.5F,
                                                       .dashed = true}
                                     : look::PartStyle{.fill = look::field,
                                                       .outline = look::edge},
                       2.0F);
    const auto ink = parts::to_juce(filled ? look::ink_on_light : look::ink);
    const auto area = box.toFloat();
    // A flag on its pole, in the place's colour if it has one.
    g.setColour(ink);
    g.fillRect(area.getX() + 5.0F, area.getY() + 5.0F, 1.5F, 11.0F);
    juce::Path cloth;
    cloth.addTriangle(area.getX() + 6.5F, area.getY() + 5.0F, area.getX() + 14.0F,
                      area.getY() + 8.5F, area.getX() + 6.5F, area.getY() + 12.0F);
    if (place.colour) {
        g.setColour(juce::Colour(place.colour->red, place.colour->green, place.colour->blue));
    }
    g.fillPath(cloth);
    g.setColour(ink);
    g.setFont(flag_font());
    g.drawText(utf8(place.name),
               box.withTrimmedLeft(18).withTrimmedRight(place.stops || place.waits ? sign_room : 0),
               juce::Justification::centredLeft, true);
    const float sign = area.getRight() - 14.0F;
    if (place.waits) {
        juce::Path hourglass;
        hourglass.startNewSubPath(sign, area.getY() + 6.0F);
        hourglass.lineTo(sign + 8.0F, area.getY() + 6.0F);
        hourglass.lineTo(sign, area.getY() + 15.0F);
        hourglass.lineTo(sign + 8.0F, area.getY() + 15.0F);
        hourglass.closeSubPath();
        g.strokePath(hourglass, juce::PathStrokeType(1.3F));
    } else if (place.stops) {
        g.fillRect(sign, area.getY() + 6.0F, 9.0F, 9.0F);
    }
}

} // namespace place_flag

PlaceFlags::PlaceFlags(PlacesModel& model, Surroundings with)
    : model_(model), with_(std::move(with))
{
    setTitle("Places");
    setWantsKeyboardFocus(true);
    show_state();
}

PlaceFlags::~PlaceFlags() = default;

void PlaceFlags::show_state()
{
    auto places = model_.places();
    if (places == places_) {
        return;
    }
    places_ = std::move(places);
    if (selected() == nullptr) {
        selected_.reset();
    }
    // Tab goes past where there is nothing.
    setWantsKeyboardFocus(!places_.empty());
    told();
}

void PlaceFlags::told()
{
    repaint();
    if (auto* const handler = getAccessibilityHandler()) {
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
    }
}

const PlaceFlags::View* PlaceFlags::selected() const
{
    const auto found = selected_ ? std::ranges::find(places_, *selected_, &View::id) : places_.end();
    return found == places_.end() ? nullptr : &*found;
}

juce::Rectangle<int> PlaceFlags::bounds_of(const View& place) const
{
    // Held to numbers that a rectangle can have, far zoomed in.
    const auto x = static_cast<int>(std::lround(
        std::clamp(with_.sight().x_of(static_cast<double>(place.at)), -1.0e6, 1.0e6)));
    return {x, 0, place_flag::width(place), place_flag::height};
}

const PlaceFlags::View* PlaceFlags::place_at(juce::Point<int> at) const
{
    // The one on top there.
    for (auto place = places_.rbegin(); place != places_.rend(); ++place) {
        if (bounds_of(*place).contains(at)) {
            return &*place;
        }
    }
    return nullptr;
}

bool PlaceFlags::hitTest(int x, int y)
{
    return place_at({x, y}) != nullptr || (typing_ != nullptr && typing_->getBounds().contains(x, y));
}

void PlaceFlags::paint(juce::Graphics& g)
{
    for (const View& place : places_) {
        if (const auto box = bounds_of(place); box.intersects(getLocalBounds())) {
            place_flag::paint(g, box, place, selected_ == place.id);
        }
    }
}

juce::String PlaceFlags::text_of(const View& place) const
{
    return utf8(with_.position_text(place.at)) + (place.stops ? ", stops here" : "")
           + (place.waits ? ", waits" : "");
}

std::vector<PaintedPart> PlaceFlags::painted_parts() const
{
    std::vector<PaintedPart> parts;
    for (const View& place : places_) {
        parts.push_back({.role = "place", .name = utf8(place.name), .value = text_of(place),
                         .bounds = bounds_of(place),
                         .colour = place.colour ? std::optional(juce::Colour(place.colour->red,
                                                                             place.colour->green,
                                                                             place.colour->blue))
                                                : std::nullopt,
                         .selected = selected_ == place.id, .pending = place.waits});
    }
    return parts;
}

std::optional<juce::Rectangle<int>> PlaceFlags::focus_within() const
{
    const View* const place = selected();
    const auto bounds = place != nullptr ? bounds_of(*place).getIntersection(getLocalBounds())
                                         : juce::Rectangle<int>();
    return bounds.isEmpty() ? getLocalBounds() : bounds;
}

std::unique_ptr<juce::AccessibilityHandler> PlaceFlags::createAccessibilityHandler()
{
    return handler_for_parts(*this, [this]() -> juce::String {
        const View* const place = selected();
        return place != nullptr ? utf8(place->name) + ", " + text_of(*place)
                                : juce::String(static_cast<int>(places_.size()))
                                      + (places_.size() == 1 ? " place" : " places");
    });
}

void PlaceFlags::select(std::optional<PlaceId> place)
{
    if (place != selected_) {
        selected_ = place;
        told();
    }
}

void PlaceFlags::mouseDown(const juce::MouseEvent& event)
{
    end_typing(true);
    grabKeyboardFocus();
    const View* const place = place_at(event.getPosition());
    held_.reset();
    dragged_ = false;
    if (place == nullptr) {
        return;
    }
    select(place->id);
    if (event.mods.isPopupMenu()) {
        open_menu(*place);
        return;
    }
    held_ = place->id;
    from_ = place->at;
    gesture_ = Gesture::start();
}

void PlaceFlags::mouseDrag(const juce::MouseEvent& event)
{
    if (!held_ || (!dragged_ && event.getDistanceFromDragStart() < least_drag)) {
        return;
    }
    dragged_ = true;
    const Tick to =
        from_ + std::llround(with_.sight().ticks_in(event.getDistanceFromDragStartX()));
    (void)model_.move(*held_, event.mods.isAltDown() ? to : with_.snapped(to), gesture_);
    show_state();
}

void PlaceFlags::mouseUp(const juce::MouseEvent&)
{
    if (const auto place = std::exchange(held_, std::nullopt); place && !dragged_) {
        model_.go(*place);
    }
    gesture_ = {};
}

bool PlaceFlags::keyPressed(const juce::KeyPress& key)
{
    const View* const place = selected();
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) {
        if (place != nullptr) {
            remove(place->id);
        }
        return true; // always ours while the keys are here
    }
    if (is_menu_key(key)) {
        if (place != nullptr) {
            open_menu(*place);
        }
        return true;
    }
    if (place != nullptr && key == juce::KeyPress(juce::KeyPress::returnKey)) {
        key_mouse::keys_went();
        model_.go(place->id);
        return true;
    }
    if (place != nullptr && key == juce::KeyPress(juce::KeyPress::F2Key)) {
        rename(place->id);
        return true;
    }
    const auto way = arrow_of(key);
    if (!way || way->x == 0 || places_.empty()) {
        return false;
    }
    key_mouse::keys_went();
    if (place == nullptr || key.getModifiers().isCommandDown()) {
        const auto last = std::ssize(places_) - 1;
        const auto n = place == nullptr ? (way->x > 0 ? 0 : last)
                                        : place - places_.data() + way->x;
        select(places_[static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(n, 0, last))].id);
        return true;
    }
    const Tick bar = with_.bar_at(place->at);
    (void)model_.move(place->id, std::max<Tick>(place->at + way->x * bar, 0));
    show_state();
    return true;
}

void PlaceFlags::open_menu(const View& place)
{
    juce::PopupMenu menu;
    const juce::Component::SafePointer<PlaceFlags> self(this);
    const auto item = [&](const juce::String& name, bool ticked, const auto& act) {
        menu.addItem(name, true, ticked, [self, act] {
            if (self != nullptr) {
                act(*self);
                self->show_state();
            }
        });
    };
    const PlaceId id = place.id;
    item(place.waits ? "Do Not Go There" : "Go There", false,
         [id](PlaceFlags& owner) { owner.model_.go(id); });
    item("Loop to the Next Place", false,
         [id](PlaceFlags& owner) { owner.with_.say(owner.model_.loop_from(id)); });
    menu.addSeparator();
    item("Rename Place...", false, [id](PlaceFlags& owner) { owner.rename(id); });
    add_colour_menu(menu, place.colour, [self, id](std::optional<engine::Colour> colour) {
        if (self != nullptr) {
            self->with_.say(self->model_.set_colour(id, colour));
            self->show_state();
        }
    });
    item("Stop Here", place.stops, [id, stops = place.stops](PlaceFlags& owner) {
        owner.with_.say(owner.model_.set_stops(id, !stops));
    });
    item("Delete Place", false, [id](PlaceFlags& owner) { owner.remove(id); });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withTargetScreenArea(
        localAreaToGlobal(bounds_of(place).getIntersection(getLocalBounds()))));
}

void PlaceFlags::remove(PlaceId place)
{
    with_.say(model_.remove(place));
    show_state();
}

void PlaceFlags::go_to(PlaceId place)
{
    show_state();
    select(place);
    grabKeyboardFocus();
}

void PlaceFlags::rename(PlaceId id)
{
    end_typing(false);
    show_state();
    select(id);
    const View* const place = selected();
    if (place == nullptr) {
        return;
    }
    typing_ = std::make_unique<juce::TextEditor>();
    typing_->setTitle("Place name");
    typing_->setText(utf8(place->name), false);
    typing_->selectAll();
    typing_->onReturnKey = [this] { end_typing(true); };
    typing_->onEscapeKey = [this] { end_typing(false); };
    typing_->onFocusLost = [this] { end_typing(true); };
    addAndMakeVisible(*typing_);
    typing_->setBounds(bounds_of(*place)
                           .withWidth(std::max(bounds_of(*place).getWidth(), 120))
                           .withHeight(getHeight())
                           .constrainedWithin(getLocalBounds()));
    typing_->grabKeyboardFocus();
}

void PlaceFlags::end_typing(bool take)
{
    if (typing_ == nullptr) {
        return;
    }
    // Taken out first, and destroyed after its own callback returns.
    auto typing = std::shared_ptr<juce::TextEditor>(std::move(typing_));
    const bool had_keys = typing->hasKeyboardFocus(true);
    removeChildComponent(typing.get());
    juce::MessageManager::callAsync([typing] {});
    const juce::String name = typing->getText().trim();
    // What it is called without a name of its own does not become one.
    if (const View* const place = selected(); take && place != nullptr && name != utf8(place->name)) {
        with_.say(model_.rename(place->id, name.toStdString()));
        show_state();
    }
    if (had_keys) {
        grabKeyboardFocus();
    }
}

} // namespace evenflow::app
