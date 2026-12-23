// SPDX-License-Identifier: AGPL-3.0-or-later

#include "find_panel.hpp"

#include "keyboard_focus.hpp"
#include "look_and_feel.hpp"
#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>

namespace evenflow::app {

namespace {

constexpr int margin = 6;
constexpr int field_height = 30;
constexpr int row_height = 26;
constexpr int most_rows = 10; // in sight

juce::String text(const std::string& utf8) { return juce::String::fromUTF8(utf8.c_str()); }

} // namespace

FindPanel::FindPanel()
{
    field_.setTitle("Name");
    field_.setFont(parts::font(16.0F));
    dress_field(field_, true);
    field_.setTextToShowWhenEmpty("A track, Scene, clip or device", parts::to_juce(look::muted));
    field_.onTextChange = [this] { catch_up(); };
    field_.addKeyListener(this);
    addAndMakeVisible(field_);
    keep_focus_away(list_);
    list_.setTitle("Found");
    list_.setRowHeight(row_height);
    addAndMakeVisible(list_);
}

FindPanel::~FindPanel()
{
    field_.removeKeyListener(this);
}

void FindPanel::open()
{
    if (!isVisible()) {
        had_focus_ = juce::Component::getCurrentlyFocusedComponent();
    }
    field_.setText({}, juce::dontSendNotification);
    search();
    setVisible(true);
    toFront(false);
    field_.grabKeyboardFocus();
}

void FindPanel::close()
{
    // The keys go on where they went before.
    const bool had = hasKeyboardFocus(true);
    setVisible(false);
    if (had && had_focus_ != nullptr && had_focus_->isShowing()) {
        had_focus_->grabKeyboardFocus();
    }
}

int FindPanel::wanted_height() const
{
    const int rows = std::min(most_rows, static_cast<int>(found_.size()));
    return 2 * margin + field_height + (rows == 0 ? 0 : margin + rows * row_height);
}

void FindPanel::paint(juce::Graphics& g)
{
    parts::paint_shape(g, getLocalBounds().toFloat(),
                       {.fill = look::panel, .outline = look::ink, .line_width = 1.5F});
}

void FindPanel::resized()
{
    auto area = getLocalBounds().reduced(margin);
    field_.setBounds(area.removeFromTop(field_height));
    area.removeFromTop(margin);
    list_.setBounds(area);
}

void FindPanel::catch_up()
{
    if (field_.getText() != searched_) {
        search();
    }
}

void FindPanel::search()
{
    searched_ = field_.getText();
    found_ = on_search ? on_search(searched_.toStdString()) : std::vector<Found>{};
    list_.updateContent();
    list_.repaint();
    if (found_.empty()) {
        list_.deselectAllRows();
    } else {
        list_.selectRow(0);
    }
    if (on_resize) {
        on_resize();
    }
}

bool FindPanel::keyPressed(const juce::KeyPress& key, juce::Component*)
{
    catch_up(); // the field tells of what was typed only after the next key, if that is fast
    const int row = list_.getSelectedRow();
    if (key == juce::KeyPress::escapeKey) {
        close();
    } else if (key == juce::KeyPress::returnKey) {
        go(row);
    } else if (key == juce::KeyPress::downKey) {
        list_.selectRow(std::min(row + 1, getNumRows() - 1));
    } else if (key == juce::KeyPress::upKey) {
        list_.selectRow(std::max(row - 1, 0));
    } else {
        return false;
    }
    return true;
}

void FindPanel::go(int row)
{
    if (row < 0 || row >= getNumRows()) {
        return;
    }
    const Found to = found_[static_cast<std::size_t>(row)];
    close();
    if (on_go) {
        on_go(to);
    }
}

void FindPanel::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    go(row);
}

juce::String FindPanel::getNameForRow(int row)
{
    if (row < 0 || row >= getNumRows()) {
        return {};
    }
    const Found& one = found_[static_cast<std::size_t>(row)];
    return text(one.name + ", " + one.what + (one.where.empty() ? "" : ", " + one.where));
}

void FindPanel::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool chosen)
{
    if (row < 0 || row >= getNumRows()) {
        return;
    }
    const Found& one = found_[static_cast<std::size_t>(row)];
    if (chosen) {
        g.setColour(parts::to_juce(look::ink));
        g.fillRect(0, 0, width, height);
    }
    auto area = juce::Rectangle<int>(width, height).reduced(8, 0);
    g.setFont(parts::font(look::smallest_text));
    g.setColour(parts::to_juce(chosen ? look::ink_on_light : look::muted));
    g.drawText(text(one.what), area.removeFromRight(76), juce::Justification::centredRight, true);
    area.removeFromRight(8);
    const auto name_font = parts::font(look::usual_text, parts::Weight::semi_bold);
    const auto name = text(one.name);
    const int name_width =
        std::min(area.getWidth(), static_cast<int>(parts::width_of(name, name_font)) + 12);
    auto name_area = area.removeFromLeft(name_width);
    g.drawText(text(one.where), area, juce::Justification::centredLeft, true);
    g.setFont(name_font);
    g.setColour(parts::to_juce(chosen ? look::ink_on_light : look::ink));
    g.drawText(name, name_area, juce::Justification::centredLeft, true);
}

} // namespace evenflow::app
