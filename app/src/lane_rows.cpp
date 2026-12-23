// SPDX-License-Identifier: AGPL-3.0-or-later

#include "lane_rows.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"
#include "remove_button.hpp"
#include "track_text.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace evenflow::app {

using engine::ModulationDestination;
using engine::TrackId;

namespace {

constexpr int edge_reach = 4;
constexpr int stripe = 4; // of the track's colour

int height_of(const LanesModel::Open& open)
{
    return std::clamp(LaneRows::lane_height + open.taller, LaneRows::least_height,
                      LaneRows::most_height);
}

} // namespace

// ---- One head ----------------------------------------------------------------------------

class LaneRows::Head final : public juce::Component, public PaintsParts {
public:
    Head(LaneRows& owner, const ModulationDestination& destination)
        : owner_(owner), destination_(destination)
    {
        release_.setTooltip("Taken over by hand; click to give it back to its automation");
        release_.onClick = [this] { owner_.model_.release(destination_); };
        close_.setTooltip("Closes this lane; its automation stays");
        close_.onClick = [this] {
            owner_.model_.close(destination_);
            owner_.with_.changed();
        };
        keep_focus_away(release_);
        addChildComponent(release_);
        addAndMakeVisible(close_);
    }

    void show(const LanesModel::LaneView& view, juce::Colour colour, const juce::String& whose)
    {
        const juce::String name = utf8(view.name);
        const juce::String of = view.of.empty() ? whose : utf8(view.of);
        const juce::String value = utf8(view.value);
        const juce::String state = utf8(LanesModel::state_text(view));
        const bool held = view.state == LanesModel::State::held;
        if (name == name_ && of == of_ && value == value_ && state == state_ && held == held_
            && colour == colour_) {
            return;
        }
        name_ = name;
        of_ = of;
        value_ = value;
        state_ = state;
        held_ = held;
        colour_ = colour;
        const juce::String full = of.isEmpty() ? name : name + ", " + of;
        setTitle("Lane: " + full);
        release_.setTitle("Release lane: " + full);
        close_.setTitle("Close lane: " + full);
        release_.setVisible(held);
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(parts::to_juce(look::bar));
        g.setColour(colour_);
        g.fillRect(getLocalBounds().withWidth(stripe));
        g.setColour(parts::to_juce(look::line));
        g.fillRect(getLocalBounds().withTop(getHeight() - 1).withTrimmedLeft(stripe));
        g.setColour(parts::to_juce(look::edge));
        g.fillRect(12, 7, 1, 8);
        g.fillRect(12, 15, 6, 1);

        auto first = getLocalBounds().withHeight(22).withTrimmedLeft(26).withTrimmedRight(62);
        const auto bold = parts::font(look::usual_text, parts::Weight::semi_bold);
        const auto plain = parts::font();
        const auto value = first.removeFromRight(
            std::min(juce::roundToInt(parts::width_of(value_, bold)) + 6, 110));
        g.setColour(parts::to_juce(look::ink));
        g.setFont(bold);
        g.drawText(value_, value, juce::Justification::centredRight, true);
        const auto name = first.removeFromLeft(
            std::min(juce::roundToInt(parts::width_of(name_, bold)) + 2, first.getWidth()));
        g.drawText(name_, name, juce::Justification::centredLeft, true);
        g.setFont(plain);
        g.setColour(parts::to_juce(look::muted));
        g.drawText(of_, first.withTrimmedLeft(6), juce::Justification::centredLeft, true);

        if (held_) {
            g.setColour(parts::to_juce(look::live));
            g.setFont(bold);
        }
        g.drawText(state_, state_bounds(), juce::Justification::centredLeft, true);
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        return {{.role = "lane", .name = of_.isEmpty() ? name_ : name_ + ", " + of_,
                 .value = state_.isEmpty() ? value_ : value_ + ", " + state_,
                 .bounds = getLocalBounds().withHeight(22), .colour = colour_}};
    }

    void resized() override
    {
        close_.setBounds(getWidth() - 28, 1, 22, 22);
        release_.setBounds(getWidth() - 62 - 64, 23, 64, std::min(getHeight() - 25, 22));
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        setMouseCursor(on_edge(event) ? juce::MouseCursor::UpDownResizeCursor
                                      : juce::MouseCursor::NormalCursor);
    }
    void mouseDown(const juce::MouseEvent& event) override
    {
        resizes_ = on_edge(event) && !event.mods.isPopupMenu();
        height_ = getHeight();
        if (event.mods.isPopupMenu()) {
            open_menu();
        } else if (!resizes_) {
            owner_.focus_on(destination_);
        }
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (resizes_) {
            const int height = std::clamp(height_ + event.getDistanceFromDragStartY(),
                                          least_height, most_height);
            owner_.model_.set_taller(destination_, height - lane_height);
            owner_.with_.changed();
        }
    }
    void mouseUp(const juce::MouseEvent&) override { resizes_ = false; }

private:
    [[nodiscard]] bool on_edge(const juce::MouseEvent& event) const
    {
        return event.y >= getHeight() - edge_reach;
    }
    [[nodiscard]] juce::Rectangle<int> state_bounds() const
    {
        return getLocalBounds().withTop(23).withHeight(18).withTrimmedLeft(26)
            .withTrimmedRight(held_ ? 130 : 8);
    }
    void open_menu()
    {
        juce::PopupMenu menu;
        const juce::Component::SafePointer<Head> self(this);
        const auto view = owner_.model_.view(destination_);
        menu.addItem("Delete Automation", view && !view->points.empty(), false, [self] {
            if (self != nullptr) {
                self->owner_.with_.say(self->owner_.model_.remove(self->destination_));
            }
        });
        menu.addItem("Close Lane", [self] {
            if (self != nullptr) {
                self->close_.triggerClick();
            }
        });
        menu.showMenuAsync(
            juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
    }

    LaneRows& owner_;
    ModulationDestination destination_;
    juce::String name_;
    juce::String of_;
    juce::String value_;
    juce::String state_;
    juce::Colour colour_;
    bool held_ = false;
    bool resizes_ = false;
    int height_ = 0;
    juce::TextButton release_{"Release"};
    RemoveButton close_;
};

// ---- What opens more ---------------------------------------------------------------------

class LaneRows::More final : public juce::Component {
public:
    More(LaneRows& owner, TrackId track) : owner_(owner), track_(track)
    {
        add_.setTooltip("Opens a lane for any parameter of this track");
        add_.onClick = [this] { offer(); };
        all_.setTitle("Show all with automation");
        all_.setTooltip("Opens every lane that has automation, on all tracks");
        all_.onClick = [this] {
            owner_.model_.show_all_automated();
            owner_.with_.changed();
        };
        for (juce::TextButton* const button : {&add_, &all_}) {
            keep_focus_away(*button);
            addAndMakeVisible(*button);
        }
        show();
    }
    [[nodiscard]] TrackId track() const { return track_; }

    void show()
    {
        add_.setTitle("Add lane: " + owner_.with_.name_of(track_));
        if (const auto colour = owner_.with_.colour_of(track_); colour != colour_) {
            colour_ = colour;
            repaint();
        }
    }
    void paint(juce::Graphics& g) override
    {
        g.setColour(colour_);
        g.fillRect(getLocalBounds().withWidth(stripe));
    }
    void resized() override
    {
        auto area = getLocalBounds().reduced(0, 2).withTrimmedLeft(26).withTrimmedRight(4);
        add_.setBounds(area.removeFromLeft(110));
        area.removeFromLeft(6);
        all_.setBounds(area.removeFromLeft(158));
    }

private:
    // Those with automation first; the rest under what they are part of.
    void offer()
    {
        juce::PopupMenu menu;
        std::vector<std::pair<std::string, juce::PopupMenu>> parts;
        const juce::Component::SafePointer<More> self(this);
        bool automated = false;
        bool line = false;
        for (const LanesModel::Offer& each : owner_.model_.offers(track_)) {
            const auto open = [self, destination = each.destination] {
                if (self == nullptr) {
                    return;
                }
                LaneRows& owner = self->owner_;
                const std::string refused = owner.model_.show(destination);
                owner.with_.changed(); // `self` can be gone after this
                if (refused.empty()) {
                    owner.focus_on(destination);
                } else {
                    owner.with_.say(refused);
                }
            };
            const juce::String name = utf8(each.name);
            if (each.automated) {
                menu.addItem(each.of.empty() ? name : name + " (" + utf8(each.of) + ")", true,
                             each.open, open);
                automated = true;
                continue;
            }
            if (automated && !std::exchange(line, true)) {
                menu.addSeparator();
            }
            if (each.of.empty()) {
                menu.addItem(name, true, each.open, open);
                continue;
            }
            // In the order they come; two Devices of one name share theirs.
            auto part = std::ranges::find(parts, each.of, [](const auto& p) { return p.first; });
            if (part == parts.end()) {
                part = parts.insert(parts.end(), {each.of, juce::PopupMenu()});
            }
            part->second.addItem(name, true, each.open, open);
        }
        if (!parts.empty()) {
            menu.addSeparator();
        }
        for (auto& [name, items] : parts) {
            menu.addSubMenu(utf8(name), items);
        }
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&add_));
    }

    LaneRows& owner_;
    TrackId track_;
    juce::Colour colour_;
    juce::TextButton add_{"+ Lane"};
    juce::TextButton all_{"Show all with automation"};
};

// ---- All of them -------------------------------------------------------------------------

struct LaneRows::Lane {
    ModulationDestination destination;
    std::unique_ptr<Head> head;
    std::unique_ptr<CurveView> curve;
};

LaneRows::LaneRows(LanesModel& model, Surroundings surroundings)
    : model_(model), with_(std::move(surroundings))
{
}

LaneRows::~LaneRows() = default;

int LaneRows::room_under(TrackId track)
{
    if (!model_.unfolded(track)) {
        return 0;
    }
    int room = more_height + gap;
    for (const LanesModel::Open& open : model_.open(track)) {
        room += height_of(open) + gap;
    }
    return room;
}

int LaneRows::room_without_row()
{
    int room = 0;
    for (const LanesModel::Open& open : model_.without_row()) {
        room += height_of(open) + gap;
    }
    return room;
}

LaneRows::Lane& LaneRows::lane_for(const ModulationDestination& destination)
{
    const auto old = std::ranges::find_if(
        lanes_, [&](const auto& lane) { return lane->destination == destination; });
    if (old != lanes_.end()) {
        return **old;
    }
    CurveView::Surroundings time = with_.time;
    time.say = with_.say;
    time.value_text = [this, destination](double value) {
        return model_.text(destination, value);
    };
    time.value_of = [this, destination](const std::string& text) {
        return model_.value(destination, text);
    };
    time.copy = [this](PointEditor::Copied copied) { copied_ = std::move(copied); };
    time.copied = [this]() -> const PointEditor::Copied* { return copied_ ? &*copied_ : nullptr; };
    time.keep = [this, destination](const engine::AutomationPoints& points, const char* name) {
        with_.say(model_.set_points(destination, points, name));
        (void)show_state(); // as the Project has it now, or still
    };
    auto lane = std::make_unique<Lane>(Lane{destination, std::make_unique<Head>(*this, destination),
                                            std::make_unique<CurveView>(std::move(time))});
    return *lanes_.emplace_back(std::move(lane));
}

std::vector<LanesModel::Open> LaneRows::all_open()
{
    std::vector<LanesModel::Open> all;
    for (const TrackId track : tracks_) {
        std::ranges::copy(model_.open(track), std::back_inserter(all));
    }
    std::ranges::copy(model_.without_row(), std::back_inserter(all));
    return all;
}

void LaneRows::place(const std::vector<Place>& places, juce::Component& heads,
                     juce::Component& curves, juce::Component& pinned_heads,
                     juce::Component& pinned_curves)
{
    tracks_.clear();
    for (const Place& place : places) {
        if (place.track) {
            tracks_.push_back(*place.track);
        }
    }
    placed_ = all_open();
    // Those closed go, but not under their own click.
    const auto keep_until_later = [](auto part) {
        if (auto* const parent = part->getParentComponent()) {
            parent->removeChildComponent(part.get());
        }
        juce::MessageManager::callAsync([kept = std::shared_ptr(std::move(part))] {});
    };
    std::erase_if(lanes_, [&](std::unique_ptr<Lane>& lane) {
        if (std::ranges::find(placed_, lane->destination, &LanesModel::Open::destination)
            != placed_.end()) {
            return false;
        }
        keep_until_later(std::move(lane->head));
        keep_until_later(std::move(lane->curve));
        return true;
    });
    unfolded_.clear();
    std::ranges::copy_if(tracks_, std::back_inserter(unfolded_),
                         [this](TrackId track) { return model_.unfolded(track); });
    std::erase_if(more_, [&](std::unique_ptr<More>& more) {
        if (std::ranges::find(unfolded_, more->track()) != unfolded_.end()) {
            return false;
        }
        keep_until_later(std::move(more));
        return true;
    });

    for (const Place& place : places) {
        juce::Component& in_heads = place.track ? heads : pinned_heads;
        juce::Component& in_curves = place.track ? curves : pinned_curves;
        int y = 0;
        for (const LanesModel::Open& open :
             place.track ? model_.open(*place.track) : model_.without_row()) {
            Lane& lane = lane_for(open.destination);
            const int height = height_of(open);
            in_heads.addAndMakeVisible(*lane.head);
            in_curves.addAndMakeVisible(*lane.curve);
            lane.head->setBounds(0, place.heads_y + y, in_heads.getWidth(), height);
            lane.curve->setBounds(0, place.curves_y + y, in_curves.getWidth(), height);
            y += height + gap;
        }
        if (place.track && model_.unfolded(*place.track)) {
            const auto old = std::ranges::find_if(
                more_, [&](const auto& more) { return more->track() == *place.track; });
            More& more = old != more_.end()
                             ? **old
                             : *more_.emplace_back(std::make_unique<More>(*this, *place.track));
            in_heads.addAndMakeVisible(more);
            more.setBounds(0, place.heads_y + y, in_heads.getWidth(), more_height);
        }
    }
    (void)show_state();
}

bool LaneRows::show_state()
{
    for (const auto& lane : lanes_) {
        const auto view = model_.view(lane->destination);
        const TrackId track = model_.track_of(lane->destination);
        const auto colour = with_.colour_of(track);
        if (!view) {
            lane->head->show({.name = "?", .value = "not there now"}, colour, {});
            lane->curve->setVisible(false);
            continue;
        }
        const bool pinned = std::ranges::find(tracks_, track) == tracks_.end();
        lane->head->show(*view, colour, pinned ? with_.name_of(track) : juce::String());
        using State = LanesModel::State;
        lane->curve->setVisible(true);
        lane->curve->setTitle("Points: " + utf8(view->name)
                              + (pinned ? ", " + with_.name_of(track) : juce::String()));
        lane->curve->show({.points = view->points,
                           .range = view->range,
                           .level = view->level,
                           .counts = view->state == State::counts,
                           .waits = view->state == State::held || view->state == State::driven,
                           .hand = view->state == State::held ? std::optional(view->now)
                                                              : std::nullopt});
    }
    for (const auto& more : more_) {
        more->show();
    }
    std::vector<TrackId> unfolded;
    std::ranges::copy_if(tracks_, std::back_inserter(unfolded),
                         [this](TrackId track) { return model_.unfolded(track); });
    return all_open() != placed_ || unfolded != unfolded_;
}

void LaneRows::repaint_curves()
{
    for (const auto& lane : lanes_) {
        lane->curve->repaint();
    }
}

juce::Component* LaneRows::head_of(const ModulationDestination& destination)
{
    const auto lane = std::ranges::find_if(
        lanes_, [&](const auto& each) { return each->destination == destination; });
    return lane != lanes_.end() ? (*lane)->head.get() : nullptr;
}

void LaneRows::focus_on(const ModulationDestination& destination)
{
    const auto lane = std::ranges::find_if(
        lanes_, [&](const auto& each) { return each->destination == destination; });
    if (lane != lanes_.end() && (*lane)->curve->isShowing()) {
        (*lane)->curve->grabKeyboardFocus();
    }
}

// ---- The button of a track ----------------------------------------------------------------

LanesButton::LanesButton() : juce::Button({})
{
    keep_focus_away(*this);
}

void LanesButton::show(const juce::String& track, std::size_t automated, bool open)
{
    const juce::String title = "Lanes: " + track;
    if (title != getTitle()) {
        setTitle(title);
    }
    if (automated != count_ || getTooltip().isEmpty()) {
        count_ = automated;
        setButtonText(juce::String(static_cast<int>(automated)));
        setTooltip(automated == 0
                       ? juce::String("The lanes of this track. No parameter has automation yet")
                       : "The lanes of this track, where " + juce::String(static_cast<int>(automated))
                             + (automated == 1 ? " parameter has" : " parameters have")
                             + " automation");
        repaint();
    }
    setToggleState(open, juce::dontSendNotification);
}

int LanesButton::wanted_width() const
{
    if (count_ == 0) {
        return 24;
    }
    return 28
           + juce::roundToInt(parts::width_of(
               getButtonText(), parts::font(look::usual_text, parts::Weight::semi_bold)));
}

void LanesButton::paintButton(juce::Graphics& g, bool over, bool)
{
    const bool on = getToggleState();
    const auto area = getLocalBounds().toFloat();
    if (on || over) {
        g.setColour(parts::to_juce(on ? look::ink : look::field));
        g.fillRoundedRectangle(area, 3.0F);
    }
    const auto ink = on ? look::ink_on_light : count_ > 0 ? look::ink : look::muted;
    parts::paint_bent_line(g, area.withWidth(24.0F).withSizeKeepingCentre(13.0F, 9.0F), ink);
    if (count_ > 0) {
        g.setColour(parts::to_juce(ink));
        g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        g.drawText(getButtonText(), area.withTrimmedLeft(22.0F), juce::Justification::centredLeft,
                   false);
    }
}

} // namespace evenflow::app
