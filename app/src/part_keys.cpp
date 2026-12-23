// SPDX-License-Identifier: AGPL-3.0-or-later

#include "part_keys.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>

namespace evenflow::app {

namespace key_mouse {

namespace {

int& presses()
{
    static int count = 0;
    return count;
}

// Each press comes long after the one before, so that no two make a double-click.
juce::int64 next_time()
{
    static juce::int64 last = 0;
    last = std::max(last + 2 * juce::MouseEvent::getDoubleClickTimeout(),
                    juce::Time::currentTimeMillis());
    return last;
}

void press(juce::Component& view, juce::Point<int> from, juce::Point<int> to,
           juce::ModifierKeys mods)
{
    auto* const peer = view.getPeer();
    if (peer == nullptr) {
        return;
    }
    // A peer may be gone after any of these: a click can close a window.
    const juce::Component::SafePointer<juce::Component> window(&peer->getComponent());
    const auto send = [&window](juce::Point<float> screen, juce::ModifierKeys held,
                                juce::int64 time) {
        if (window == nullptr || window->getPeer() == nullptr) {
            return;
        }
        juce::ComponentPeer& to_peer = *window->getPeer();
        to_peer.handleMouseEvent(juce::MouseInputSource::InputSourceType::mouse,
                                 to_peer.globalToLocal(screen), held,
                                 juce::MouseInputSource::defaultPressure,
                                 juce::MouseInputSource::defaultOrientation, time);
    };
    const auto start = view.localPointToGlobal(from.toFloat());
    const auto end = view.localPointToGlobal(to.toFloat());
    const auto free = mods.withoutMouseButtons();
    const juce::int64 time = next_time();
    ++presses();
    send(start, free, time);
    send(start, mods, time);
    if (from != to) {
        send(start + (end - start) * 0.5F, mods, time);
        send(end, mods, time);
    }
    send(end, free, time);
}

} // namespace

void click(juce::Component& view, juce::Point<int> at, juce::ModifierKeys with)
{
    press(view, at, at,
          with.withoutMouseButtons().withFlags(juce::ModifierKeys::leftButtonModifier));
}

void open_menu(juce::Component& view, juce::Point<int> at)
{
    press(view, at, at, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
}

void drag(juce::Component& view, juce::Point<int> from, juce::Point<int> to)
{
    press(view, from, to, juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier));
}

namespace {

int real_presses()
{
    return juce::Desktop::getInstance().getMouseButtonClickCounter() - presses();
}

int& presses_then()
{
    static int then = -1;
    return then;
}

} // namespace

void keys_went()
{
    presses_then() = real_presses();
}

bool keys_lead()
{
    return presses_then() == real_presses();
}

} // namespace key_mouse

bool is_menu_key(const juce::KeyPress& key)
{
    return key == juce::KeyPress(juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0);
}

std::optional<juce::Point<int>> arrow_of(const juce::KeyPress& key)
{
    using Point = juce::Point<int>;
    return key.isKeyCode(juce::KeyPress::leftKey)    ? std::optional(Point(-1, 0))
           : key.isKeyCode(juce::KeyPress::rightKey) ? std::optional(Point(1, 0))
           : key.isKeyCode(juce::KeyPress::upKey)    ? std::optional(Point(0, -1))
           : key.isKeyCode(juce::KeyPress::downKey)  ? std::optional(Point(0, 1))
                                                     : std::nullopt;
}

namespace {

class Told final : public juce::AccessibilityTextValueInterface {
public:
    explicit Told(std::function<juce::String()> told) : told_(std::move(told)) {}
    bool isReadOnly() const override { return true; }
    juce::String getCurrentValueAsString() const override { return told_(); }
    void setValueAsString(const juce::String&) override {}

private:
    std::function<juce::String()> told_;
};

} // namespace

std::unique_ptr<juce::AccessibilityHandler> handler_for_parts(juce::Component& view,
                                                              std::function<juce::String()> told)
{
    return std::make_unique<juce::AccessibilityHandler>(
        view, juce::AccessibilityRole::unspecified, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{std::make_unique<Told>(std::move(told))});
}

// ---- PartKeys ------------------------------------------------------------------------

PartKeys::PartKeys(juce::Component& view, const PaintsParts& parts,
                   std::initializer_list<const char*> roles, int drag_step)
    : view_(view), parts_(parts), drag_step_(drag_step)
{
    for (const char* const role : roles) {
        roles_.add(role);
    }
    view_.setWantsKeyboardFocus(true);
}

std::vector<PaintedPart> PartKeys::all() const
{
    auto parts = parts_.painted_parts();
    std::erase_if(parts, [this](const PaintedPart& part) {
        return !roles_.contains(part.role)
               || !part.bounds.intersects(view_.getLocalBounds());
    });
    return parts;
}

std::optional<PaintedPart> PartKeys::part() const
{
    const auto parts = all();
    const PaintedPart* found = nullptr;
    int nearest = std::numeric_limits<int>::max();
    // Several can have one name, such as the notes of one pitch.
    for (const PaintedPart& part : parts) {
        const int far = part.bounds.getCentre().getDistanceFrom(place_);
        if (part.role == role_ && part.name == name_ && far < nearest) {
            found = &part;
            nearest = far;
        }
    }
    return found != nullptr ? std::optional(*found) : std::nullopt;
}

std::optional<juce::Rectangle<int>> PartKeys::bounds() const
{
    const auto now = part();
    return now ? std::optional(now->bounds.getIntersection(view_.getLocalBounds())) : std::nullopt;
}

juce::String PartKeys::told() const
{
    const auto now = part();
    if (!now) {
        return {};
    }
    return now->role + " " + now->name + (now->value.isEmpty() ? juce::String() : ": " + now->value)
           + (now->selected ? ", selected" : "") + (now->on ? ", on" : "");
}

void PartKeys::to_selected()
{
    const auto parts = all();
    const PaintedPart* nearest = nullptr;
    for (const PaintedPart& each : parts) {
        if (each.selected
            && (nearest == nullptr
                || each.bounds.getCentre().getDistanceSquaredFrom(place_)
                       < nearest->bounds.getCentre().getDistanceSquaredFrom(place_))) {
            nearest = &each;
        }
    }
    if (nearest != nullptr) {
        role_ = nearest->role;
        name_ = nearest->name;
        place_ = nearest->bounds.getCentre();
    }
}

bool PartKeys::key_pressed(const juce::KeyPress& key)
{
    const auto parts = all();
    const auto now = part();
    const auto go_to = [this](const PaintedPart& to) {
        role_ = to.role;
        name_ = to.name;
        place_ = to.bounds.getCentre();
        key_mouse::keys_went();
        if (auto* const handler = view_.getAccessibilityHandler()) {
            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        }
    };
    const auto mods = key.getModifiers();
    if (const auto arrow = arrow_of(key); arrow && !mods.isCommandDown() && !mods.isShiftDown()) {
        if (parts.empty()) {
            return false;
        }
        if (!now) {
            const auto selected = std::ranges::find(parts, true, &PaintedPart::selected);
            go_to(selected != parts.end() ? *selected : parts.front());
            return true;
        }
        if (mods.isAltDown()) {
            const auto from = now->bounds.getCentre();
            const auto to = from + *arrow * drag_step_;
            place_ = to;
            key_mouse::drag(view_, from, to);
            return true;
        }
        // The nearest one on that side; one straight ahead before one further to the side.
        const PaintedPart* best = nullptr;
        int least = std::numeric_limits<int>::max();
        for (const PaintedPart& each : parts) {
            const auto way = each.bounds.getCentre() - now->bounds.getCentre();
            const int ahead = way.x * arrow->x + way.y * arrow->y;
            const int aside = std::abs(way.x * arrow->y) + std::abs(way.y * arrow->x);
            if (ahead > 0 && ahead + 3 * aside < least) {
                least = ahead + 3 * aside;
                best = &each;
            }
        }
        if (best != nullptr) {
            go_to(*best);
        }
        return true;
    }
    if (!now) {
        return false;
    }
    if (key.isKeyCode(juce::KeyPress::returnKey) && !mods.isAltDown()) {
        key_mouse::click(view_, now->bounds.getCentre(), mods);
        return true;
    }
    if (is_menu_key(key)) {
        key_mouse::open_menu(view_, now->bounds.getCentre());
        return true;
    }
    return false;
}

bool alt_held(const juce::KeyPress& key)
{
#if JUCE_LINUX
    // As JUCE numbers the keys without a character: X's Alt_L and Alt_R.
    constexpr int left_alt = 0x1000'00e9;
    constexpr int right_alt = 0x1000'00ea;
    if (juce::KeyPress::isKeyCurrentlyDown(left_alt)
        || juce::KeyPress::isKeyCurrentlyDown(right_alt)) {
        return true;
    }
#endif
    return key.getModifiers().isAltDown();
}

} // namespace evenflow::app
