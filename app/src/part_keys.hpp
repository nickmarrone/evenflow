// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <vector>

namespace evenflow::app {

// A view that has the keyboard focus for something inside it, which has no component of
// its own: FocusMark draws the yellow line around that (UI-63).
class HasFocusWithin {
public:
    HasFocusWithin() = default;
    virtual ~HasFocusWithin() = default;
    HasFocusWithin(const HasFocusWithin&) = delete;
    HasFocusWithin& operator=(const HasFocusWithin&) = delete;

    // In the view's coordinates; none if there is nothing.
    [[nodiscard]] virtual std::optional<juce::Rectangle<int>> focus_within() const = 0;
};

// What the mouse would do at a place of a view, for a key (UI-64). It goes the way of the
// real mouse, so whatever answers a click there answers this.
namespace key_mouse {

void click(juce::Component& view, juce::Point<int> at, juce::ModifierKeys with = {});
void open_menu(juce::Component& view, juce::Point<int> at);
void drag(juce::Component& view, juce::Point<int> from, juce::Point<int> to);
// Whether a key was used to go somewhere since the mouse was last pressed. Whoever goes
// somewhere for a key says so.
void keys_went();
[[nodiscard]] bool keys_lead();

} // namespace key_mouse

// Whether Alt is held with the key. On many Linux keyboards Alt is Meta when Shift was held
// before it, and JUCE's modifiers then lack it; but it knows which keys are down.
[[nodiscard]] bool alt_held(const juce::KeyPress& key);

// Shift+F10, which opens what a right-click does.
[[nodiscard]] bool is_menu_key(const juce::KeyPress& key);
// One place to the side or up and down for an arrow; none for another key. What is held
// with it does not matter.
[[nodiscard]] std::optional<juce::Point<int>> arrow_of(const juce::KeyPress& key);

// Tells a screen reader what of a view the keys are on, as the view's value (UI-65).
[[nodiscard]] std::unique_ptr<juce::AccessibilityHandler>
handler_for_parts(juce::Component& view, std::function<juce::String()> told);

// Lets the keys work the parts that a view paints itself (UI-64): the arrows go from one to
// the next, Return clicks it, Shift+F10 opens its menu, and with Alt the arrows drag it.
// The view passes on its keys, and what it tells screen readers.
class PartKeys {
public:
    // The roles of the parts that the keys go to. The view must outlive this.
    PartKeys(juce::Component& view, const PaintsParts& parts,
             std::initializer_list<const char*> roles, int drag_step = 4);

    bool key_pressed(const juce::KeyPress& key);
    // Puts the keys on what is selected, unless they are on something that is.
    void to_selected();
    // Puts them on this one.
    void to(const PaintedPart& part);
    [[nodiscard]] std::optional<PaintedPart> part() const;
    [[nodiscard]] std::optional<juce::Rectangle<int>> bounds() const;
    [[nodiscard]] juce::String told() const;

private:
    [[nodiscard]] std::vector<PaintedPart> all() const;

    juce::Component& view_;
    const PaintsParts& parts_;
    juce::StringArray roles_;
    int drag_step_;
    juce::String role_; // the part the keys are on; a change of the view can take it away
    juce::String name_;
    juce::Point<int> place_;
};

} // namespace evenflow::app
