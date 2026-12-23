// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "control_cell.hpp"
#include "keyboard_focus.hpp"
#include "modulated_control.hpp"
#include "named_row.hpp"

#include <evenflow/app/chain_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <functional>
#include <memory>

namespace evenflow::app {

// One setting, of an effect of Evenflow's own (FX-8) or of a Modulator (UI-91), in a cell: a
// slider with its value over it, a switch or a list. It shows what moves it (UI-92), and
// lies under a Map button while a Source waits that can (UI-93).
class SettingCell final : public juce::Component, public juce::SettableTooltipClient {
public:
    using Setting = ChainModel::EffectSettingView;

    // `shown_name` is what it says; its own name is the setting's.
    SettingCell(const Setting& setting, const juce::String& shown_name)
    {
        setInterceptsMouseClicks(false, true);
        const juce::String name(setting.name);
        switch (setting.type) {
        case Setting::Type::flag:
            toggle_ = std::make_unique<juce::ToggleButton>();
            toggle_->onClick = [this] { tell(toggle_->getToggleState() ? 1.0 : 0.0, {}); };
            row_ = std::make_unique<NamedRow>(shown_name, *toggle_, 34);
            break;
        case Setting::Type::list:
            list_ = std::make_unique<ChoiceBox>();
            for (std::size_t n = 0; n < setting.choices.size(); ++n) {
                list_->addItem(juce::String::fromUTF8(setting.choices[n].c_str()),
                               static_cast<int>(n) + 1);
            }
            list_->on_choice = [this] { tell(list_->getSelectedId() - 1, {}); };
            row_ = std::make_unique<NamedRow>(shown_name, *list_);
            break;
        case Setting::Type::number:
        case Setting::Type::decibels:
            number_ = std::make_unique<ControlCell>(shown_name, setting.control);
            number_->slider().setTooltip(name + "; double-click for the default");
            number_->on_change = [this] { tell(number_->slider().getValue(), number_->slider().gesture()); };
            addAndMakeVisible(*number_);
            break;
        }
        if (row_) {
            addAndMakeVisible(*row_);
        }
        control().setTitle(name);
        keep_focus_away(control());
        modulated_.now.setTitle(name + " now");
        addChildComponent(modulated_.now);
        // Over the control while a Source is picked to map (MOD-10).
        MapButton& map = number_ ? number_->map_button() : modulated_.map;
        map.setTitle("Map " + name);
        map.setTooltip("Modulates this setting with the Source picked");
        map.onClick = [this] {
            if (on_map) {
                on_map();
            }
        };
        if (!number_) {
            addChildComponent(modulated_.tag);
            addChildComponent(modulated_.map);
        }
    }

    std::function<void(double, Gesture)> on_set;
    std::function<void()> on_map;

    void set_tip(const juce::String& tip)
    {
        if (number_) {
            number_->slider().setTooltip(tip);
        } else if (toggle_) {
            toggle_->setTooltip(tip);
        } else {
            list_->setTooltip(tip);
        }
    }
    // Whether it does anything now. For one that a Range sets, show() has said it.
    void show_in_use(bool in_use)
    {
        if (!driven_) {
            control().setEnabled(in_use);
            if (number_) {
                number_->setEnabled(in_use);
            }
        }
    }

    void show(const Setting& setting, bool mapping)
    {
        const bool mappable = mapping && setting.modulatable;
        const NowText text = [&](double value) { return text_of(setting, value); };
        bool moved = false;
        driven_ = setting.modulation.driven;
        if (number_) {
            number_->follow(setting.value);
            moved = show_modulation(number_->slider(), modulated_.now, setting.modulation, text);
            number_->show_sources(setting.modulation);
            number_->offer_mapping(mappable);
            number_->setEnabled(number_->slider().isEnabled());
        } else {
            if (toggle_) {
                toggle_->setToggleState(setting.value >= 0.5, juce::dontSendNotification);
            } else {
                list_->follow(static_cast<int>(setting.value) + 1);
            }
            moved = modulated_.show(control(), setting.modulation, text, mappable);
        }
        if (moved) {
            resized();
        }
    }

    void resized() override
    {
        const auto area = getLocalBounds();
        const bool moves = modulated_.now.isVisible();
        if (number_) {
            number_->keep(moves ? now_width : 0);
            number_->setBounds(area);
            modulated_.now.setBounds(area.withTrimmedTop(18).removeFromRight(now_width));
        } else {
            const int tag = moves ? modulated_.tag.wanted_width() : 0;
            row_->keep(moves ? now_width + tag : 0);
            row_->setBounds(area);
            auto beside = area.withTrimmedLeft(area.getWidth() - now_width - tag);
            modulated_.now.setBounds(beside.removeFromRight(now_width));
            modulated_.tag.setBounds(beside);
            modulated_.map.setBounds(area);
        }
    }

private:
    static constexpr int now_width = 54;

    [[nodiscard]] juce::Component& control() const
    {
        return number_   ? static_cast<juce::Component&>(number_->slider())
               : toggle_ ? static_cast<juce::Component&>(*toggle_)
                         : static_cast<juce::Component&>(*list_);
    }

    void tell(double value, Gesture gesture)
    {
        if (on_set) {
            on_set(value, gesture);
        }
    }

    // What the setting's value is now, in words.
    [[nodiscard]] juce::String text_of(const Setting& setting, double value) const
    {
        if (number_) {
            return number_->slider().getTextFromValue(value);
        }
        if (toggle_) {
            return value >= 0.5 ? "On" : "Off";
        }
        const auto choice = static_cast<std::size_t>(std::max(value, 0.0));
        return choice < setting.choices.size() ? juce::String(setting.choices[choice])
                                               : juce::String();
    }

    bool driven_ = false;
    std::unique_ptr<ControlCell> number_;
    std::unique_ptr<juce::ToggleButton> toggle_;
    std::unique_ptr<ChoiceBox> list_;
    std::unique_ptr<NamedRow> row_;
    ModulatedControl modulated_;
};

} // namespace evenflow::app
