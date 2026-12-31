// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "source_tags.hpp"

#include <evenflow/app/control_modulation.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace evenflow::app {

// A control that a Source can move, which has *Show Automation* and *Show in Perform* in its
// right-click menu (AUT-11, PRJ-43). It learns what it is a control of with each showing of its modulation.
class HasControlMenu {
public:
    HasControlMenu() = default;
    virtual ~HasControlMenu() = default;
    HasControlMenu(const HasControlMenu&) = delete;
    HasControlMenu& operator=(const HasControlMenu&) = delete;
    HasControlMenu(HasControlMenu&&) = delete;
    HasControlMenu& operator=(HasControlMenu&&) = delete;

    void set_destination(const std::optional<engine::ModulationDestination>& destination)
    {
        destination_ = destination;
    }
    // The same for a control that may be one of these.
    static void tell(juce::Component& control, const ControlModulation& modulation)
    {
        if (auto* const own = dynamic_cast<HasControlMenu*>(&control)) {
            own->set_destination(modulation.destination);
        }
    }

    // Where a controller that waits to be picked up stands (MAP-8), as the control counts.
    [[nodiscard]] std::optional<double> controller_waits_at() const
    {
        const auto* const guide = SourceGuide::current();
        return guide != nullptr && destination_ ? guide->waits_at(*destination_) : std::nullopt;
    }

protected:
    void add_control_items(juce::PopupMenu& menu) const
    {
        auto* const guide = SourceGuide::current();
        if (guide != nullptr && destination_) {
            guide->add_control_items(menu, *destination_);
        }
    }
    // The menu, at the pointer, for a control that has nothing else in it.
    void open_control_menu(juce::Component& at) const
    {
        juce::PopupMenu menu;
        add_control_items(menu);
        if (menu.getNumItems() > 0) {
            menu.showMenuAsync(
                juce::PopupMenu::Options().withTargetComponent(&at).withMousePosition());
        }
    }

private:
    std::optional<engine::ModulationDestination> destination_;
};

// A button or a list with that menu. The right button does nothing else to it.
template <class Control>
class WithControlMenu : public Control, public HasControlMenu {
public:
    using Control::Control;

    void mouseDown(const juce::MouseEvent& event) override
    {
        menu_open_ = event.mods.isPopupMenu();
        if (menu_open_) {
            open_control_menu(*this);
        } else {
            Control::mouseDown(event);
        }
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!menu_open_) {
            Control::mouseDrag(event);
        }
    }
    void mouseUp(const juce::MouseEvent& event) override
    {
        if (!menu_open_) {
            Control::mouseUp(event);
        }
        menu_open_ = false;
    }

private:
    bool menu_open_ = false; // the press that is going on opened it
};

} // namespace evenflow::app
