// SPDX-License-Identifier: AGPL-3.0-or-later

#include "chain_view.hpp"

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 5;

juce::String text_of(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
}

} // namespace

ChainView::ChainView(ChainModel& model, const PluginCatalog& catalog)
    : model_(model), catalog_(catalog)
{
    pick_.setTooltip("Picks the Instrument this MIDI Track plays through");
    pick_.onClick = [this] { show_picker(); };
    remove_.setTooltip("Takes the Instrument off this MIDI Track");
    remove_.onClick = [this] {
        if (view_.shown) {
            remove(view_.target);
        }
    };
    // Space plays and stops from wherever the user last clicked, so a click
    // on a button does not make the button take the space bar.
    for (auto* button : {&pick_, &remove_}) {
        button->setWantsKeyboardFocus(false);
        button->setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(*button);
    }
    refresh();
    startTimerHz(refreshes_per_second);
}

ChainView::~ChainView()
{
    stopTimer();
}

void ChainView::timerCallback()
{
    refresh();
    repaint();
}

void ChainView::refresh()
{
    ChainModel::View view = model_.view();
    if (view.shown != view_.shown || view.target != view_.target) {
        message_.clear(); // what was said was about another track
    }
    view_ = std::move(view);
    const bool midi = view_.shown && view_.takes_instrument;
    pick_.setVisible(midi);
    remove_.setVisible(midi);
    pick_.setButtonText(view_.instrument ? "Replace..." : "Choose...");
    remove_.setEnabled(view_.instrument.has_value());
}

void ChainView::resized()
{
    auto area = getLocalBounds().reduced(8, 6);
    remove_.setBounds(area.removeFromRight(80));
    area.removeFromRight(6);
    pick_.setBounds(area.removeFromRight(110));
}

void ChainView::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.15f));
    g.setFont(juce::FontOptions(14.0f));
    auto area = getLocalBounds().reduced(8, 4);
    area.removeFromRight(getWidth() - pick_.getX());

    juce::String line;
    auto colour = juce::Colours::lightgrey;
    if (!view_.shown) {
        line = "Select a track to see its chain.";
        colour = juce::Colours::grey;
    } else if (!view_.takes_instrument) {
        line = text_of(view_.track_name) + ": an Audio Track holds audio effects only.";
    } else if (!view_.instrument) {
        line = text_of(view_.track_name) + ": no Instrument. Choose one to play this track's notes.";
    } else {
        line = text_of(view_.track_name) + ": Instrument " + text_of(view_.instrument->text);
        if (view_.instrument->state == InstrumentStatus::State::not_found
            || view_.instrument->state == InstrumentStatus::State::no_host
            || view_.instrument->state == InstrumentStatus::State::not_loaded) {
            colour = juce::Colours::orange;
        }
    }
    g.setColour(colour);
    g.drawFittedText(line, area.removeFromTop(area.getHeight() / 2 + 2),
                     juce::Justification::centredLeft, 1);
    if (!message_.empty()) {
        g.setColour(juce::Colours::orange);
        g.drawFittedText(text_of(message_), area, juce::Justification::centredLeft, 1);
    }
}

void ChainView::show_picker()
{
    if (!view_.shown || !view_.takes_instrument) {
        return;
    }
    juce::Component::SafePointer<ChainView> self(this);
    const ChainModel::Target target = view_.target; // the track it is opened for
    const auto item = [&](juce::PopupMenu& menu, const InstrumentChoice& choice) {
        const bool current = choice.id == view_.instrument_id && view_.instrument.has_value();
        menu.addItem(text_of(choice.name), true, current, [self, target, choice] {
            if (self != nullptr) {
                self->choose(target, choice);
            }
        });
    };

    juce::PopupMenu menu;
    const auto choices = catalog_.instruments();
    if (!catalog_.scanned()) {
        menu.addItem("Looking for plugins...", false, false, [] {});
    } else if (choices.empty()) {
        menu.addItem("No instruments found", false, false, [] {});
    } else if (choices.size() <= flat_menu_limit) {
        for (const InstrumentChoice& choice : choices) {
            item(menu, choice);
        }
    } else {
        for (const InstrumentGroup& group : catalog_.instrument_groups()) {
            juce::PopupMenu vendor;
            for (const InstrumentChoice& choice : group.instruments) {
                item(vendor, choice);
            }
            menu.addSubMenu(text_of(group.vendor), vendor);
        }
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&pick_));
}

void ChainView::choose(const ChainModel::Target& target, const InstrumentChoice& choice)
{
    message_ = model_.choose_instrument(target, choice);
    refresh();
    repaint();
}

void ChainView::remove(const ChainModel::Target& target)
{
    message_ = model_.remove_instrument(target);
    refresh();
    repaint();
}

} // namespace evenflow::app
