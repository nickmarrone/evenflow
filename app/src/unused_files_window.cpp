// SPDX-License-Identifier: AGPL-3.0-or-later

#include "unused_files_window.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <utility>

namespace evenflow::app {

namespace {

constexpr int margin = 14;
constexpr int gap = 8;
constexpr int row_height = 28;

juce::String name_of(const UnusedFilesModel::File& file)
{
    const std::u8string text = file.stored.generic_u8string();
    return juce::String::fromUTF8(reinterpret_cast<const char*>(text.data()),
                                  static_cast<int>(text.size()));
}

} // namespace

UnusedFilesPage::UnusedFilesPage(UnusedFilesModel model) : model_(std::move(model))
{
    list_.setMouseClickGrabsKeyboardFocus(false);
    list_.setTitle("Unused files");
    list_.setRowHeight(row_height);
    message_.setTitle("About the files");
    message_.setJustificationType(juce::Justification::topLeft);
    message_.setMinimumHorizontalScale(1.0F);
    all_.onClick = [this] {
        model_.tick_all(model_.ticked() < model_.files().size());
        show();
    };
    // Under a question it takes that back, and the files stay.
    cancel_.onClick = [this] {
        if (model_.asks_to_delete()) {
            look();
        } else if (auto* const window = findParentComponentOfClass<juce::DocumentWindow>()) {
            window->closeButtonPressed();
        }
    };
    remove_.onClick = [this] {
        if (model_.asks_to_delete()) {
            model_.delete_for_good();
        } else {
            model_.remove();
        }
        show();
    };
    for (juce::Component* const child :
         std::initializer_list<juce::Component*>{&text_, &list_, &all_, &message_, &cancel_, &remove_}) {
        if (child != &list_) {
            keep_focus_away(*child);
        }
        addAndMakeVisible(*child);
    }
    setSize(520, 420);
    look();
}

void UnusedFilesPage::look()
{
    model_.look();
    show();
}

void UnusedFilesPage::show()
{
    const bool asks = model_.asks_to_delete();
    const std::size_t ticked = model_.ticked();
    message_.setText(!model_.message().empty() ? utf8(model_.message())
                     : ticked == 0
                         ? juce::String("Tick what is to go.")
                         : juce::String(static_cast<int>(ticked))
                               + (ticked == 1 ? " file, " : " files, ")
                               + juce::String(size_text(model_.ticked_bytes())),
                     juce::dontSendNotification);
    remove_.setButtonText(asks ? "Delete for good" : "Move to trash");
    remove_.setEnabled(ticked > 0);
    cancel_.setButtonText(asks ? "Keep them" : "Close");
    all_.setEnabled(!model_.files().empty());
    all_.setButtonText(ticked > 0 && ticked == model_.files().size() ? "Tick none" : "Tick all");
    list_.updateContent();
    list_.repaint();
}

void UnusedFilesPage::resized()
{
    auto area = getLocalBounds().reduced(margin);
    text_.setBounds(area.removeFromTop(row_height));
    auto buttons = area.removeFromBottom(row_height);
    all_.setBounds(buttons.removeFromLeft(90));
    remove_.setBounds(buttons.removeFromRight(130));
    buttons.removeFromRight(gap);
    cancel_.setBounds(buttons.removeFromRight(100));
    area.removeFromBottom(gap);
    message_.setBounds(area.removeFromBottom(2 * row_height - gap));
    area.removeFromBottom(gap);
    list_.setBounds(area);
}

int UnusedFilesPage::getNumRows()
{
    return static_cast<int>(model_.files().size());
}

juce::String UnusedFilesPage::getNameForRow(int row)
{
    if (row < 0 || row >= getNumRows()) {
        return {};
    }
    const UnusedFilesModel::File& file = model_.files()[static_cast<std::size_t>(row)];
    return name_of(file) + ", " + juce::String(size_text(file.bytes))
           + (file.ticked ? ", ticked" : "");
}

void UnusedFilesPage::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool)
{
    if (row < 0 || row >= getNumRows()) {
        return;
    }
    const UnusedFilesModel::File& file = model_.files()[static_cast<std::size_t>(row)];
    const auto line = juce::Rectangle<int>(width, height);
    const auto box = line.withWidth(height).withSizeKeepingCentre(14, 14).toFloat();
    g.setColour(parts::to_juce(look::ink));
    if (file.ticked) {
        g.fillRect(box);
        g.setColour(parts::to_juce(look::ink_on_light));
        juce::Path tick;
        tick.startNewSubPath(box.getX() + 3.0F, box.getCentreY());
        tick.lineTo(box.getCentreX() - 0.5F, box.getBottom() - 3.5F);
        tick.lineTo(box.getRight() - 2.5F, box.getY() + 3.5F);
        g.strokePath(tick, juce::PathStrokeType(2.0F));
        g.setColour(parts::to_juce(look::ink));
    } else {
        g.drawRect(box, 1.5F);
    }
    g.setFont(parts::font(look::usual_text));
    auto words = line.withTrimmedLeft(height + 4).withTrimmedRight(gap);
    g.drawText(juce::String(size_text(file.bytes)), words.removeFromRight(80),
               juce::Justification::centredRight);
    g.drawText(name_of(file), words, juce::Justification::centredLeft, true);
}

void UnusedFilesPage::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    switch_tick(row);
}

void UnusedFilesPage::switch_tick(int row)
{
    if (row >= 0 && row < getNumRows()) {
        const auto at = static_cast<std::size_t>(row);
        model_.tick(at, !model_.files()[at].ticked);
        show();
    }
}

} // namespace evenflow::app
