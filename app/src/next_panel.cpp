// SPDX-License-Identifier: AGPL-3.0-or-later

#include "next_panel.hpp"

#include "track_text.hpp"
#include "parts.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int margin = 10;
constexpr int change_height = 36;
constexpr int title_height = 28;
constexpr int row = 27;
constexpr int field_height = 24;
constexpr int button_height = 26;
constexpr int large_button_height = 46;
constexpr int names_width = 80;
constexpr int small_change_height = 76; // over what still sounds, or places
constexpr int under_places = 9;
constexpr int rows = 2 + NextActionEditor::wide_rows;

} // namespace

NextPanel::NextPanel(GridModel& grid, ClipModel& clips) : grid_(grid), clips_(clips)
{
    for (const auto& [label, text] :
         {std::pair{&mode_name_, "Launch"}, {&quantization_name_, "At"}}) {
        label->setText(text, juce::dontSendNotification);
        label->setColour(juce::Label::textColourId, parts::to_juce(look::muted));
        label->setBorderSize({});
        addChildComponent(label);
    }
    mode_.setTitle("Launch mode");
    mode_.setTooltip("What pressing and releasing the clip's launch control does");
    juce::StringArray modes;
    for (const engine::LaunchMode mode : launch_mode_choices) {
        modes.add(utf8(launch_mode_name(mode)));
    }
    (void)mode_.offer(modes, 1);
    mode_.on_choice = [this] {
        const auto item = static_cast<std::size_t>(mode_.getSelectedId() - 1);
        if (item < launch_mode_choices.size()) {
            told(clips_.set_launch_mode(clip_.target, launch_mode_choices[item]));
        }
    };
    quantization_.setTitle("Launch quantization");
    quantization_.setTooltip("When a launch of this clip takes effect");
    juce::StringArray quantizations{"Global"};
    for (const engine::LaunchQuantization& choice : launch_quantization_choices()) {
        quantizations.add(utf8(launch_quantization_name(choice)));
    }
    (void)quantization_.offer(quantizations, 1);
    quantization_.on_choice = [this] {
        const int item = quantization_.getSelectedId() - 2;
        const auto choices = launch_quantization_choices();
        told(clips_.set_launch_quantization(
            clip_.target, item < 0 ? std::nullopt
                                   : std::optional(choices.at(static_cast<std::size_t>(item)))));
    };
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &mode_, &quantization_, &next_action_}) {
        part->setMouseClickGrabsKeyboardFocus(false);
        addChildComponent(part);
    }
    stop_all_.setTooltip("Stops every track's clip at the next boundary");
    stop_all_.onClick = [this] { grid_.stop_all(); };
    cancel_.setTooltip("Drops every launch and stop that waits");
    cancel_.onClick = [this] { grid_.cancel_launches(); };
    for (juce::TextButton* const button : {&stop_all_, &cancel_}) {
        button->setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(button);
    }
    show_state();
}

void NextPanel::told(const std::string& message) const
{
    if (on_message) {
        on_message(message);
    }
}

void NextPanel::show_large(bool large)
{
    if (std::exchange(large_, large) != large) {
        resized();
        repaint();
    }
}

void NextPanel::list_sounding(PerformModel& model)
{
    sounding_ = std::make_unique<SoundingList>(model);
    sounding_->setTitle("Still sounding");
    sounding_->on_message = [this](const std::string& message) { told(message); };
    addChildComponent(*sounding_);
    resized();
}

void NextPanel::list_places(PlacesModel& model)
{
    places_ = std::make_unique<PlacesList>(model);
    addChildComponent(*places_);
    resized();
}

bool NextPanel::shares_room() const
{
    return large_ && (lists_sounding() || (places_ != nullptr && !places_->empty()));
}

int NextPanel::places_height() const
{
    if (places_ == nullptr) {
        return 0;
    }
    // In Perform what still sounds keeps room for two; in Build the clip gives way.
    const int above = large_ ? small_change_height : change_height;
    const int below = (large_ ? large_button_height : button_height) + margin
                      + (lists_sounding() ? 110 : 0);
    const int high = places_->height_for(getWidth() - 2 * (margin + 2),
                                         getHeight() - above - below - under_places);
    return high == 0 ? 0 : high + under_places;
}

juce::Rectangle<int> NextPanel::change_bounds() const
{
    if (shares_room()) {
        return getLocalBounds().withHeight(small_change_height);
    }
    return large_ ? getLocalBounds().withTrimmedBottom(large_button_height + margin)
                  : getLocalBounds().withHeight(change_height);
}

bool NextPanel::room_for_clip() const
{
    return !large_
           && getHeight() >= change_height + places_height() + title_height + rows * row
                                 + button_height + 2 * margin;
}

void NextPanel::show_state()
{
    if (large_ && sounding_ != nullptr) {
        sounding_->refresh();
    }
    if (sounding_ != nullptr && sounding_->isVisible() != (large_ && !sounding_->empty())) {
        sounding_->setVisible(!sounding_->isVisible());
        repaint(); // the change gives it room, or takes it back
        resized();
        return;
    }
    if (places_ != nullptr && places_->refresh()) {
        resized(); // which comes here again
        repaint();
        return;
    }
    auto next = grid_.next_change();
    if (next != next_) {
        next_ = std::move(next);
        repaint(change_bounds());
    }
    auto clip = clips_.view();
    if (const auto at = grid_.selection(); at.kind == GridModel::Selection::Kind::clip) {
        clip.colour = grid_.slot(at.track, at.scene).colour; // the track's, if it has none
    } else {
        clip.shown = false; // one of the Timeline is not launched
    }
    if (clip.shown != clip_.shown || clip.name != clip_.name || clip.colour != clip_.colour) {
        repaint();
    }
    clip_ = std::move(clip);
    const bool shown = clip_.shown && room_for_clip();
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &mode_name_, &quantization_name_, &mode_, &quantization_, &next_action_}) {
        part->setVisible(shown);
    }
    if (!shown) {
        return;
    }
    const auto mode = std::ranges::find(launch_mode_choices, clip_.launch_mode);
    mode_.follow(static_cast<int>(mode - launch_mode_choices.begin()) + 1);
    int item = 1;
    if (clip_.launch_quantization) {
        const auto choices = launch_quantization_choices();
        const auto found = std::ranges::find(choices, *clip_.launch_quantization);
        item = static_cast<int>(found - choices.begin()) + 2;
    }
    quantization_.follow(item);
    next_action_.show(clip_.next_action, clip_.signature, 1, grid_.next_choices(),
                      [this, target = clip_.target](const engine::NextAction& action,
                                                    Gesture gesture) {
                          told(clips_.set_next_action(target, action, gesture));
                      });
}

void NextPanel::resized()
{
    auto area = getLocalBounds().reduced(margin, 0);
    const int high = large_ ? large_button_height : button_height;
    auto buttons = area.removeFromBottom(high + margin - 2).withHeight(high);
    const int wide = std::min(170, (buttons.getWidth() - 8) / 2);
    stop_all_.setBounds(buttons.removeFromLeft(wide));
    buttons.removeFromLeft(8);
    cancel_.setBounds(buttons.removeFromLeft(wide));
    const int places = places_height();
    if (places_ != nullptr) {
        places_->setBounds(margin + 2, large_ ? small_change_height : change_height,
                           std::max(0, getWidth() - 2 * (margin + 2)),
                           std::max(0, places - under_places));
        places_->setVisible(places > 0);
    }
    if (sounding_ != nullptr) {
        sounding_->setBounds(getLocalBounds()
                                 .withTrimmedTop(small_change_height + places)
                                 .withBottom(getHeight() - high - margin - 4)
                                 .reduced(6, 0));
    }
    area.removeFromTop(change_height + places + title_height);
    area.setWidth(std::min(area.getWidth(), 300));
    const auto next_row = [&area] { return area.removeFromTop(row).withHeight(field_height); };
    for (const auto& [name, field] :
         {std::pair{&mode_name_, &mode_}, {&quantization_name_, &quantization_}}) {
        auto place = next_row();
        name->setBounds(place.removeFromLeft(names_width));
        field->setBounds(place);
    }
    next_action_.setBounds(area.removeFromTop(NextActionEditor::wide_rows * row));
    show_state();
}

void NextPanel::paint(juce::Graphics& g)
{
    parts::paint_shape(g, getLocalBounds().toFloat(), {.fill = look::bar}, 4.0F);
    if (large_) {
        paint_large(g);
        return;
    }
    auto area = getLocalBounds().reduced(margin + 2, 0);
    auto change = area.removeFromTop(change_height);
    g.setFont(parts::font());
    g.setColour(parts::to_juce(look::muted));
    if (!next_) {
        g.drawText("Nothing waits", change, juce::Justification::centredLeft, true);
    } else {
        g.drawText("Next", change.removeFromLeft(34), juce::Justification::centredLeft, false);
        const auto large = parts::font(22.0F, parts::Weight::bold);
        const auto left = utf8(next_->left);
        g.setColour(parts::to_juce(look::ink));
        g.setFont(large);
        g.drawText(left,
                   change.removeFromLeft(juce::roundToInt(parts::width_of(left, large)) + 2),
                   juce::Justification::centredLeft, false);
        change.removeFromLeft(10);
        g.setFont(parts::font(14.0F, parts::Weight::semi_bold));
        g.drawText(painted_parts().front().name, change, juce::Justification::centredLeft, true);
    }
    if (!clip_.shown || !room_for_clip()) {
        return;
    }
    g.setColour(parts::to_juce(look::line));
    area.removeFromTop(places_height());
    g.fillRect(0, area.getY() - 1, getWidth(), 1);
    auto title = area.removeFromTop(title_height).withTrimmedTop(2);
    g.setColour(clip_.colour ? juce::Colour(clip_.colour->red, clip_.colour->green,
                                            clip_.colour->blue)
                             : parts::to_juce(look::muted));
    g.fillRect(title.removeFromLeft(4).withSizeKeepingCentre(4, 16));
    title.removeFromLeft(7);
    const auto bold = parts::font(15.0F, parts::Weight::semi_bold);
    const auto name = utf8(clip_.name);
    g.setColour(parts::to_juce(look::ink));
    g.setFont(bold);
    const int room = std::min(juce::roundToInt(parts::width_of(name, bold)) + 2,
                              std::max(0, title.getWidth() - 100));
    g.drawText(name, title.removeFromLeft(room), juce::Justification::centredLeft, true);
    title.removeFromLeft(8);
    g.setColour(parts::to_juce(look::muted));
    g.setFont(parts::font());
    g.drawText("the selected clip", title, juce::Justification::centredLeft, true);
}

juce::String NextPanel::next_track() const
{
    const juce::String track =
        next_->track < grid_.track_count() ? utf8(grid_.track_name(next_->track)) : juce::String();
    return track + (next_->others > 0
                        ? " and " + juce::String(static_cast<int>(next_->others)) + " more"
                        : juce::String());
}

void NextPanel::paint_large(juce::Graphics& g) const
{
    auto area = change_bounds().reduced(margin + 2, 0);
    const auto line = [&](const juce::String& text, int height, float size, parts::Weight weight,
                          engine::Colour colour) {
        if (area.getHeight() >= height) {
            g.setFont(parts::font(size, weight));
            g.setColour(parts::to_juce(colour));
            g.drawText(text, area.removeFromTop(height), juce::Justification::centredLeft, true);
        }
    };
    using enum parts::Weight;
    if (shares_room() && next_) {
        area.removeFromTop(10);
        g.setFont(parts::font(14.0F));
        g.setColour(parts::to_juce(look::muted));
        g.drawText("Next", area.removeFromTop(16), juce::Justification::centredLeft, false);
        const auto left = utf8(next_->left);
        const auto large = parts::font(44.0F, bold);
        g.setFont(large);
        g.setColour(parts::to_juce(look::ink));
        g.drawText(left,
                   area.removeFromLeft(std::max(116, juce::roundToInt(parts::width_of(left, large)) + 14)),
                   juce::Justification::centredLeft, false);
        area.removeFromTop(4);
        line(next_track(), 21, 18.0F, semi_bold, look::ink);
        line("then " + utf8(next_->coming), 21, 16.0F, regular, look::ink);
        return;
    }
    line(next_ ? "Next" : "Nothing waits", 30, 16.0F, regular, look::muted);
    if (!next_) {
        return;
    }
    line(utf8(next_->left), 72, 72.0F, bold, look::ink);
    line(next_track(), 30, 22.0F, semi_bold, look::ink);
    if (!next_->playing.empty()) {
        line(utf8(next_->playing), 25, 18.0F, regular, look::muted);
    }
    line("then " + utf8(next_->coming), 25, 18.0F, regular, look::ink);
}

std::vector<PaintedPart> NextPanel::painted_parts() const
{
    PaintedPart change;
    change.role = "next change";
    change.bounds = change_bounds();
    if (!next_) {
        change.name = "Nothing waits";
        return {change};
    }
    // The track may have gone since the last refresh.
    change.name = next_->track < grid_.track_count() ? utf8(grid_.track_name(next_->track)) + ": "
                                                     : juce::String();
    change.name << utf8(large_ ? next_->coming : next_->what);
    if (next_->others > 0) {
        change.name << ", and " << static_cast<int>(next_->others) << " more";
    }
    change.value = utf8(next_->left);
    change.pending = true;
    return {change};
}

} // namespace evenflow::app
