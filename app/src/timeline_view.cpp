// SPDX-License-Identifier: AGPL-3.0-or-later

#include "timeline_view.hpp"

#include "frozen_parts.hpp"
#include "back_button.hpp"
#include "juce_text.hpp"
#include "parts.hpp"
#include "timeline_painter.hpp"
#include "track_text.hpp"

#include <evenflow/app/clip_region.hpp>
#include <evenflow/app/look.hpp>
#include <evenflow/app/status_text.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>

namespace evenflow::app {

namespace layout = timeline_layout;
using engine::Tick;

namespace {

constexpr int refreshes_per_second = 30;
constexpr float pixels_per_wheel_unit = 120.0F;
constexpr double zoom_per_wheel_unit = 2.0;
// So long after the user moved the view, Follow does not pull it back.
constexpr double looking_ms = 1'000.0;
constexpr int gap = 4;          // between the heads and the clips
constexpr int bar_room = 24;    // for a scroll bar
constexpr int bar_width = 12;
constexpr int edge_reach = 6;   // how near the mouse takes an edge
constexpr int line_width = 11;  // of the position's triangle
constexpr int fold_width = 26;
constexpr double most_taller = layout::most_row_height - layout::least_row_height;

ControlSpec row_height_control()
{
    return {.min = 0.0, .max = most_taller, .default_value = 0.0, .unit = "pt", .decimals = 0};
}

juce::String text_of(Tick tick, const engine::TempoMap& song)
{
    return position_text(tick, song.meter_at(tick));
}

} // namespace

// ---- The loop range and the ruler --------------------------------------------------------

class TimelineView::Ruler final : public juce::Component,
                                  public PaintsParts,
                                  public HasFocusWithin,
                                  public juce::SettableTooltipClient {
public:
    explicit Ruler(TimelineView& owner) : owner_(owner)
    {
        setTitle("Ruler");
        setTooltip("Click to go there. Drag the loop range by its middle or its ends");
        setWantsKeyboardFocus(true);
    }

    void paint(juce::Graphics& g) override
    {
        const auto ground = getLocalBounds();
        g.setColour(parts::to_juce(look::bar));
        g.fillRect(ground.withHeight(layout::Sizes{}.loop_height - 1));
        g.setColour(parts::to_juce(look::panel));
        g.fillRect(ground.withTrimmedTop(layout::Sizes{}.loop_height).withTrimmedBottom(2));

        const bool on = owner_.model_.loops();
        const bool punches = owner_.model_.punches();
        const auto range = loop_bounds();
        parts::paint_shape(g, range.toFloat(),
                           on ? look::PartStyle{.fill = look::ink}
                              : look::PartStyle{.fill = look::bar,
                                                .outline = punches ? look::ink : look::edge,
                                                .line_width = punches ? 2.0F : 1.0F},
                           2.0F);
        g.setColour(parts::to_juce(look::edge));
        g.fillRect(range.withWidth(5));
        g.fillRect(range.withLeft(range.getRight() - 5));
        const auto seen = range.getIntersection(getLocalBounds());
        g.setFont(parts::font(look::smallest_text, parts::Weight::semi_bold));
        if (punches) {
            // Record's own sign, which there is room for also where there is none for words.
            const bool words = seen.getWidth() > 70;
            const auto sign = juce::Rectangle<float>(11.0F, 11.0F)
                                  .withCentre(seen.getCentre().toFloat().translated(
                                      words ? -20.0F : 0.0F, 0.0F));
            g.setColour(parts::to_juce(on ? look::ink_on_light : look::ink));
            if (seen.getWidth() > 24) {
                g.drawEllipse(sign.reduced(0.75F), 1.5F);
                g.fillEllipse(sign.reduced(3.5F));
            }
            if (words) {
                g.drawText("Punch", seen.withLeft(static_cast<int>(sign.getRight()) + 4),
                           juce::Justification::centredLeft, false);
            }
        } else if (seen.getWidth() > 70) {
            g.setColour(parts::to_juce(on ? look::ink_on_light : look::muted));
            g.drawText(on ? "Loop" : "Loop off", seen, juce::Justification::centred, false);
        }

        const int top = owner_.sizes_.loop_height;
        const int height = owner_.sizes_.ruler_height - 2;
        for (const layout::Mark& mark : owner_.marks()) {
            const auto x = static_cast<float>(mark.x);
            const bool named = !mark.label.empty();
            g.setColour(parts::to_juce(named ? look::edge : look::line));
            g.fillRect(x, static_cast<float>(named ? top : top + height / 2), 1.0F,
                       static_cast<float>(named ? height : height - height / 2));
            if (named) {
                g.setColour(parts::to_juce(look::ink));
                g.setFont(parts::font(owner_.large() ? 15.0F : look::usual_text,
                                      mark.strong ? parts::Weight::semi_bold
                                                  : parts::Weight::regular));
                g.drawText(juce::String(mark.label), juce::Rectangle<float>(x + 5.0F,
                           static_cast<float>(top), 80.0F, static_cast<float>(height)),
                           juce::Justification::centredLeft, false);
            }
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        const engine::TempoMap& song = owner_.now_.song;
        const engine::LoopRange loop = owner_.model_.loop_range();
        const auto range = loop_bounds();
        std::vector<PaintedPart> parts{
            {.role = "ruler", .name = "Position",
             .value = text_of(owner_.now_.position, song),
             .bounds = getLocalBounds().withTrimmedTop(owner_.sizes_.loop_height)},
            {.role = "loop", .name = "Loop range",
             .value = text_of(loop.start, song) + " to " + text_of(loop.end, song)
                      + (owner_.model_.punches() ? ", Punch" : ""),
             .bounds = range, .on = owner_.model_.loops()},
            {.role = "loop start", .name = "Start of the loop",
             .value = text_of(loop.start, song), .bounds = range.withWidth(5)},
            {.role = "loop end", .name = "End of the loop",
             .value = text_of(loop.end, song),
             .bounds = range.withLeft(range.getRight() - 5)}};
        for (const layout::Mark& mark : owner_.marks()) {
            if (!mark.label.empty()) {
                parts.push_back({.role = "mark", .name = juce::String(mark.label), .value = {},
                                 .bounds = {static_cast<int>(mark.x), owner_.sizes_.loop_height,
                                            1, owner_.sizes_.ruler_height}});
            }
        }
        parts.push_back({.role = "bars", .name = "Bars in sight", .value = bars_in_sight(),
                         .bounds = getLocalBounds()});
        return parts;
    }

    // Where each bar begins, for the tests of the window: "5@96 6@120".
    [[nodiscard]] juce::String bars_in_sight() const
    {
        const engine::TempoMap& song = owner_.now_.song;
        const auto x_of = [this](Tick tick) {
            return owner_.look_.sight.x_of(static_cast<double>(tick));
        };
        juce::StringArray bars;
        Tick at = std::max<Tick>(owner_.tick_at_x(0), 0);
        {
            const engine::Meter& meter = song.meter_at(at);
            at -= (at - meter.origin) % meter.signature.ticks_per_bar();
        }
        while (x_of(at) <= getWidth()) {
            const engine::Meter& meter = song.meter_at(at);
            bars.add(juce::String(engine::bar_beat_tick(at, meter).bar) + "@"
                     + juce::String(juce::roundToInt(x_of(at))));
            const Tick next = at + meter.signature.ticks_per_bar();
            at = std::min(next, song.next_signature(at).value_or(next)); // a change begins a bar
        }
        return bars.joinIntoString(" ");
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        const Hold hold = hold_at(event.getPosition());
        setMouseCursor(hold == Hold::start || hold == Hold::end
                           ? juce::MouseCursor::LeftRightResizeCursor
                       : hold == Hold::range ? juce::MouseCursor::DraggingHandCursor
                                             : juce::MouseCursor::NormalCursor);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        grabKeyboardFocus();
        if (event.mods.isPopupMenu()) {
            held_ = Hold::none;
            const auto at = std::max<Tick>(owner_.tick_at_x(event.x), 0);
            juce::PopupMenu menu;
            const Tick there = event.mods.isAltDown() ? at : owner_.tempo_rows_->to_bar(at);
            menu.addItem("Add place here",
                         [self = juce::Component::SafePointer<TimelineView>(&owner_), there] {
                             if (self != nullptr) {
                                 self->say(self->places_model_.add(there));
                             }
                         });
            owner_.tempo_rows_->add_commands(menu, there);
            menu.showMenuAsync(
                juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
            return;
        }
        held_ = hold_at(event.getPosition());
        gesture_ = Gesture::start();
        from_ = owner_.model_.loop_range();
        if (held_ == Hold::position) {
            owner_.model_.locate(tick_at(event));
        }
        if (held_ != Hold::none) {
            keys_ = held_;
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (held_ == Hold::none || held_ == Hold::position) {
            return;
        }
        const double by = owner_.look_.sight.ticks_in(event.getDistanceFromDragStartX());
        const bool free = event.mods.isAltDown();
        const auto moved = [&](Tick tick) {
            tick += std::llround(by);
            return free ? tick : owner_.snapped(tick);
        };
        engine::LoopRange to = from_;
        if (held_ == Hold::range) {
            to.start = std::max<Tick>(moved(from_.start), 0);
            to.end = to.start + from_.end - from_.start;
        } else if (held_ == Hold::start) {
            to.start = std::min(moved(from_.start), from_.end - engine::LoopRange::least);
        } else {
            to.end = std::max(moved(from_.end), from_.start + engine::LoopRange::least);
        }
        set_loop(to);
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        held_ = Hold::none;
        gesture_ = {};
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (is_menu_key(key)) {
            // For the position, where the keys are.
            const auto at = static_cast<int>(
                owner_.look_.sight.x_of(static_cast<double>(owner_.now_.position)));
            key_mouse::open_menu(*this, {std::clamp(at, 0, getWidth() - 1), getHeight() - 4});
            return true;
        }
        const auto way = arrow_of(key);
        if (!way) {
            return false;
        }
        if (way->y != 0) {
            const int to = std::clamp(static_cast<int>(keys_) + way->y,
                                      static_cast<int>(Hold::position), static_cast<int>(Hold::end));
            keys_ = static_cast<Hold>(to);
        } else {
            const auto& signature = owner_.now_.signature;
            const Tick step = key.getModifiers().isShiftDown() ? signature.ticks_per_beat()
                                                               : signature.ticks_per_bar();
            move_by(way->x * step, step);
        }
        key_mouse::keys_went();
        repaint();
        if (auto* const handler = getAccessibilityHandler()) {
            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        }
        return true;
    }

    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override
    {
        return painted_parts()[static_cast<std::size_t>(keys_) - 1].bounds.getIntersection(
            getLocalBounds());
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return handler_for_parts(*this, [this] {
            const PaintedPart part = painted_parts()[static_cast<std::size_t>(keys_) - 1];
            return part.name + ", " + part.value;
        });
    }

private:
    // In the order of painted_parts(), from 1 on.
    enum class Hold { none, position, range, start, end };

    [[nodiscard]] juce::Rectangle<int> loop_bounds() const
    {
        const engine::LoopRange loop = owner_.model_.loop_range();
        // Held to numbers that a rectangle can have, far zoomed in.
        const auto x = [this](Tick tick) {
            return static_cast<int>(std::lround(std::clamp(
                owner_.look_.sight.x_of(static_cast<double>(tick)), -1.0e6, 1.0e6)));
        };
        const int left = x(loop.start);
        return {left, 4, std::max(x(loop.end) - left, 10), 16};
    }

    [[nodiscard]] Hold hold_at(juce::Point<int> at) const
    {
        if (at.y >= owner_.sizes_.loop_height) {
            return Hold::position;
        }
        const auto range = loop_bounds();
        const int reach = std::min(edge_reach + 5, range.getWidth() / 3);
        if (at.x < range.getX() - edge_reach || at.x > range.getRight() + edge_reach) {
            return Hold::none;
        }
        return at.x < range.getX() + reach       ? Hold::start
               : at.x >= range.getRight() - reach ? Hold::end
                                                  : Hold::range;
    }

    [[nodiscard]] Tick tick_at(const juce::MouseEvent& event) const
    {
        const auto tick = static_cast<Tick>(std::llround(owner_.look_.sight.tick_at(event.x)));
        return event.mods.isAltDown() ? tick : owner_.snapped(tick);
    }

    void move_by(Tick by, Tick step)
    {
        engine::LoopRange loop = owner_.model_.loop_range();
        switch (keys_) {
        case Hold::position: owner_.model_.step_position(by, step); return;
        case Hold::range:
            by = std::max(by, -loop.start);
            loop.start += by;
            loop.end += by;
            break;
        case Hold::start:
            loop.start = std::min(loop.start + by, loop.end - engine::LoopRange::least);
            break;
        case Hold::end:
            loop.end = std::max(loop.end + by, loop.start + engine::LoopRange::least);
            break;
        case Hold::none: return;
        }
        set_loop(loop);
    }

    void set_loop(const engine::LoopRange& range)
    {
        const std::string refused = owner_.model_.set_loop_range(range, gesture_);
        if (owner_.on_message && !refused.empty()) {
            owner_.on_message(refused);
        }
        repaint();
    }

    TimelineView& owner_;
    Hold held_ = Hold::none;
    Hold keys_ = Hold::position; // what they are on
    Gesture gesture_;
    engine::LoopRange from_;
};

// ---- The heads of the rows ---------------------------------------------------------------

class TimelineView::Heads final : public juce::Component,
                                  public PaintsParts,
                                  public HasFocusWithin {
public:
    struct Head {
        explicit Head(engine::TrackId of) : track(of), level(true) {}
        BackButton back{"Back"};
        LanesButton lanes;
        TakesButton takes;
        FrozenBadge frozen;
        GridModel::Side side{};
        engine::TrackId track;
        LevelControls level;
        std::vector<TimelineModel::Voltage> volts;
    };

    explicit Heads(TimelineView& owner) : owner_(owner)
    {
        setTitle("Tracks");
        setWantsKeyboardFocus(true);
    }

    // A head stays with its track.
    void sync()
    {
        std::vector<std::unique_ptr<Head>> heads;
        for (const Row& row : owner_.rows_) {
            const auto old = std::ranges::find_if(all_, [&row](const auto& head) {
                return head != nullptr && head->track == row.track;
            });
            if (old != all_.end()) {
                heads.push_back(std::move(*old));
                continue;
            }
            Head& head = *heads.emplace_back(std::make_unique<Head>(row.track));
            head.level.work(row.track,
                            {owner_.mixer_, owner_.inputs_, owner_.modulation_,
                             [this](const std::string& message) {
                                 if (owner_.on_message) {
                                     owner_.on_message(message);
                                 }
                             },
                             [this] { show_state(); }});
            head.level.add_to(*this);
            head.back.onClick = [this, track = row.track] {
                if (const auto at = owner_.grid_.track_position(track)) {
                    owner_.grid_.back_to_timeline(*at);
                }
            };
            addChildComponent(head.back);
            head.lanes.onClick = [this, track = row.track] {
                owner_.lanes_model_.switch_track(track);
                owner_.place_rows();
            };
            addChildComponent(head.lanes);
            head.takes.onClick = [this, track = row.track] {
                owner_.takes_model_.switch_track(track);
                owner_.place_rows();
            };
            addChildComponent(head.takes);
            addChildComponent(head.frozen);
        }
        all_ = std::move(heads);
    }

    void show_state()
    {
        const bool mapping = owner_.modulation_.mapping();
        const auto outputs = owner_.cv_outputs_();
        bool tagged = false;
        const std::vector<MixerModel::StripView> strips = owner_.mixer_.strips();
        for (std::size_t n = 0; n < all_.size() && n < owner_.rows_.size(); ++n) {
            Head& head = *all_[n];
            const auto at = owner_.mixer_.track_position(head.track);
            if (!at) {
                continue; // deleted since the last refresh
            }
            head.level.name(owner_.rows_[n].name);
            auto side = owner_.grid_.side(*at);
            head.back.show(owner_.rows_[n].name, side, owner_.large());
            const int before = under_name(head);
            head.lanes.show(owner_.rows_[n].name, owner_.lanes_model_.automated(head.track),
                            owner_.lanes_model_.unfolded(head.track));
            head.takes.show(owner_.rows_[n].name, owner_.takes_model_.rows(head.track),
                            owner_.takes_model_.open(head.track));
            if (owner_.freezing_ != nullptr) {
                (void)head.frozen.show(owner_.rows_[n].name, owner_.freezing_->state(head.track),
                                       owner_.freezing_->words(head.track));
            }
            if (side != head.side || before != under_name(head)) {
                head.side = std::move(side);
                place_lanes_button(n);
                repaint(bounds_of(n));
            }
            tagged |= head.level.show(strips.at(*at), owner_.mixer_.track_meter(*at),
                                      owner_.inputs_.view(head.track), mapping);
            auto volts = owner_.model_.voltages(*at, outputs);
            if (volts != head.volts) {
                tagged |= volts.empty() != head.volts.empty();
                head.volts = std::move(volts);
                repaint(bounds_of(n));
            }
        }
        if (tagged) {
            place();
        }
    }

    void place()
    {
        const bool large = owner_.large();
        for (std::size_t n = 0; n < all_.size() && n < owner_.heights_.count(); ++n) {
            LevelControls& level = all_[n]->level;
            level.set_large(large);
            const auto row = controls_of(n);
            const int x = name_width() + 10;
            const int fader = large ? 88 : 72;
            level.place_level({x, row.getY() + 1, fader, row.getHeight() - 2});
            // The voltages stand in its place.
            const bool heard = all_[n]->volts.empty();
            level.volume.setVisible(heard);
            level.meter.setVisible(heard);
            const int button = large ? 34 : 26;
            const int tall = large ? 32 : 24;
            const juce::Rectangle<int> mute(x + fader + 8, row.getCentreY() - tall / 2, button,
                                            tall);
            const auto solo = mute.translated(button + 4, 0);
            const auto arm = solo.translated(button + 4, 0).withWidth(tall);
            const juce::Rectangle<int> input(arm.getRight() + 4, arm.getCentreY() - 9,
                                             InputLevel::width, 18);
            level.place_buttons(mute, solo, arm, input);
            const int back = input.getRight() + 6;
            all_[n]->back.setBounds(back, solo.getY(), getWidth() - back - 4, tall);
            place_lanes_button(n);
        }
    }

    void paint(juce::Graphics& g) override
    {
        const bool large = owner_.large();
        for (std::size_t n = 0; n < owner_.rows_.size() && n < owner_.heights_.count(); ++n) {
            const auto bounds = bounds_of(n);
            if (!bounds.intersects(g.getClipBounds())) {
                continue;
            }
            const Row& row = owner_.rows_[n];
            g.setColour(parts::to_juce(look::panel));
            g.fillRect(bounds);
            g.setColour(parts::to_juce(row.colour));
            g.fillRect(bounds.withWidth(4));
            const auto name = name_bounds(n);
            if (row.selected) {
                g.setColour(parts::to_juce(look::ink));
                g.fillRect(name);
            }
            const auto ink = parts::to_juce(row.selected ? look::ink_on_light : look::ink);
            g.setColour(ink);
            auto text = name.withTrimmedLeft(8 + static_cast<int>(row.depth) * (large ? 0 : 8))
                            .withTrimmedRight(2);
            if (row.group) {
                juce::Path sign;
                const auto x = static_cast<float>(text.getX());
                const auto y = static_cast<float>(text.getCentreY());
                if (row.folded) {
                    sign.addTriangle(x + 2.0F, y - 5.0F, x + 2.0F, y + 5.0F, x + 8.0F, y);
                } else {
                    sign.addTriangle(x, y - 3.0F, x + 10.0F, y - 3.0F, x + 5.0F, y + 3.0F);
                }
                g.fillPath(sign);
                text.removeFromLeft(15);
            }
            g.setFont(parts::font(large ? 18.0F : 14.0F, parts::Weight::semi_bold));
            g.drawText(row.name, text, juce::Justification::centredLeft, true);
            paint_volts(g, n);
            paint_grid_clip(g, n);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        for (std::size_t n = 0; n < owner_.rows_.size() && n < owner_.heights_.count(); ++n) {
            const Row& row = owner_.rows_[n];
            juce::StringArray says;
            if (row.group) {
                says.add(row.folded ? "folded Group" : "Group");
            }
            if (n < all_.size()) {
                if (const auto& side = all_[n]->side; side.can_go_back() && !row.group) {
                    says.add(side.plays.empty() ? "with the Grid"
                                                : "with the Grid, plays " + utf8(side.plays));
                }
                for (const auto& volts : all_[n]->volts) {
                    says.add(utf8(volts.name) + " " + volts_text(volts));
                }
            }
            parts.push_back({.role = "track", .name = row.name, .value = says.joinIntoString(", "),
                             .bounds = name_bounds(n), .colour = parts::to_juce(row.colour),
                             .selected = row.selected});
        }
        return parts;
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        setMouseCursor(edge_at(event.getPosition()) ? juce::MouseCursor::UpDownResizeCursor
                                                    : juce::MouseCursor::NormalCursor);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        grabKeyboardFocus();
        owner_.edits_.clear_selection(); // what is worked on now is a track
        if (const auto edge = edge_at(event.getPosition()); edge && !event.mods.isPopupMenu()) {
            resized_ = owner_.rows_[*edge].track;
            height_ = owner_.heights_.height(*edge);
            return;
        }
        const auto at = row_at(event.y);
        if (!at) {
            return;
        }
        const Row& row = owner_.rows_[*at];
        if (row.group && event.x < fold_width && !event.mods.isPopupMenu()) {
            if (owner_.on_fold) {
                owner_.on_fold(row.track);
            }
            return;
        }
        owner_.select(row.track, event.mods);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (resized_) {
            owner_.set_taller(resized_, height_ + event.getDistanceFromDragStartY()
                                            - owner_.sizes_.row_height);
        }
    }
    void mouseUp(const juce::MouseEvent&) override { resized_.reset(); }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        const auto at = row_at(event.y);
        if (at && event.x < name_width() && !edge_at(event.getPosition())
            && !(owner_.rows_[*at].group && event.x < fold_width)) {
            owner_.rename(owner_.rows_[*at].track);
        }
    }

    bool keyPressed(const juce::KeyPress& key) override { return keys_.key_pressed(key); }
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override
    {
        return keys_.bounds();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return handler_for_parts(*this, [this] { return keys_.told(); });
    }

    [[nodiscard]] juce::Rectangle<int> name_bounds(std::size_t n) const
    {
        const auto row = controls_of(n);
        return {4, row.getY(), name_width() - 4, row.getHeight() / 2};
    }

private:
    // Under the name.
    void place_lanes_button(std::size_t n)
    {
        const auto name = name_bounds(n);
        LanesButton& lanes = all_[n]->lanes;
        TakesButton& takes = all_[n]->takes;
        // What is frozen comes first, and the others if they find room.
        FrozenBadge& frozen = all_[n]->frozen;
        const int badge = owner_.large() ? 0 : frozen.wanted_width();
        frozen.setBounds(name.getX() + 4, name.getBottom() + 2, badge, 19);
        frozen.setVisible(badge > 0);
        const int before = badge > 0 ? badge + 4 : 0;
        lanes.setBounds(name.getX() + 4 + before, name.getBottom() + 2, lanes.wanted_width(), 20);
        lanes.setVisible(!owner_.large()
                         && (before == 0 || lanes.getRight() <= name_width() + 4));
        takes.setBounds(lanes.getRight() + 4, lanes.getY(), takes.wanted_width(), 20);
        takes.setVisible(takes.wanted_width() > 0 && !owner_.large()
                         && (before == 0 || takes.getRight() <= name_width() + 4));
    }
    // So much of the line there the two buttons take.
    [[nodiscard]] static int under_name(const Head& head)
    {
        const int takes = head.takes.wanted_width();
        const int frozen = head.frozen.wanted_width();
        return (frozen > 0 ? frozen + 4 : 0) + head.lanes.wanted_width() + (takes > 0 ? takes + 4 : 0);
    }
    [[nodiscard]] int name_width() const { return owner_.large() ? 130 : 112; }
    [[nodiscard]] juce::Rectangle<int> bounds_of(std::size_t n) const
    {
        return {0, owner_.heights_.y(n), getWidth(), owner_.heights_.height(n)};
    }
    // They stand at the top of a row that is made higher.
    [[nodiscard]] juce::Rectangle<int> controls_of(std::size_t n) const
    {
        return bounds_of(n).withHeight(owner_.sizes_.row_height);
    }
    [[nodiscard]] std::optional<std::size_t> row_at(int y) const
    {
        const auto row = owner_.heights_.at(y);
        return row && *row < owner_.rows_.size() ? row : std::nullopt;
    }
    [[nodiscard]] std::optional<std::size_t> edge_at(juce::Point<int> at) const
    {
        const auto row = row_at(at.y);
        const int below = row ? at.y - bounds_of(*row).getBottom() : 0;
        return row && below >= -edge_reach / 2 && below < layout::row_gap ? row : std::nullopt;
    }
    [[nodiscard]] static juce::String volts_text(const TimelineModel::Voltage& voltage)
    {
        return voltage.volts ? juce::String(*voltage.volts, 2) + " V" : juce::String("no output");
    }
    // Under the name of a track that is with the Grid: what it plays there.
    void paint_grid_clip(juce::Graphics& g, std::size_t n) const
    {
        if (n >= all_.size() || owner_.rows_[n].group || !all_[n]->side.can_go_back()) {
            return;
        }
        const std::string& plays = all_[n]->side.plays;
        auto area = name_bounds(n)
                        .translated(0, name_bounds(n).getHeight())
                        .withTrimmedLeft(owner_.large() ? 8 : 8 + under_name(*all_[n]));
        g.setColour(parts::to_juce(plays.empty() ? look::muted : look::ink));
        g.setFont(parts::font(owner_.large() ? 15.0F : look::usual_text));
        if (plays.empty()) {
            g.drawText("Grid, silent", area, juce::Justification::centredLeft, true);
            return;
        }
        const auto x = static_cast<float>(area.getX());
        const auto y = static_cast<float>(area.getCentreY());
        juce::Path sign;
        sign.addTriangle(x, y - 4.5F, x, y + 4.5F, x + 7.0F, y);
        g.fillPath(sign);
        g.drawText(utf8(plays), area.withTrimmedLeft(13), juce::Justification::centredLeft, true);
    }
    void paint_volts(juce::Graphics& g, std::size_t n) const
    {
        if (n >= all_.size() || all_[n]->volts.empty()) {
            return;
        }
        auto area = controls_of(n).withX(name_width() + 10).withWidth(owner_.large() ? 88 : 72);
        const int line = area.getHeight() / 2;
        for (const TimelineModel::Voltage& voltage : all_[n]->volts) {
            const auto row = area.removeFromTop(line);
            g.setColour(parts::to_juce(look::muted));
            g.setFont(parts::font());
            g.drawText(voltage.name, row, juce::Justification::centredLeft, false);
            g.setColour(parts::to_juce(look::ink));
            g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
            g.drawText(voltage.volts ? volts_text(voltage) : juce::String("--"), row,
                       juce::Justification::centredRight, false);
        }
    }

    TimelineView& owner_;
    std::vector<std::unique_ptr<Head>> all_; // in the order of the rows
    std::optional<engine::TrackId> resized_;
    int height_ = 0;
    PartKeys keys_{*this, *this, {"track"}};
};

// ---- The clips ---------------------------------------------------------------------------

class TimelineView::Clips final : public juce::Component,
                                  public PaintsParts,
                                  public HasFocusWithin {
public:
    explicit Clips(TimelineView& owner) : owner_(owner)
    {
        setTitle("Clips");
        setOpaque(true);
        setWantsKeyboardFocus(true);
    }

    // Paints again only the rows that look different now.
    void repaint_changed()
    {
        auto now = in_sight();
        repaint_growing();
        const std::size_t edits = owner_.model_.edits();
        auto selected = std::pair{owner_.edits_.clips(), owner_.edits_.time()};
        if (selected != selected_) {
            selected_ = std::move(selected);
            repaint();
        }
        if (edits != edits_ || now.size() != seen_.size()) {
            edits_ = edits;
            repaint();
        } else {
            for (std::size_t n = 0; n < now.size(); ++n) {
                if (now[n] != seen_[n] || still_read(now[n])) {
                    repaint(0, now[n].bounds.getY(), getWidth(), now[n].bounds.getHeight());
                }
            }
        }
        seen_ = std::move(now);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(parts::to_juce(look::ground));
        const auto marks = owner_.marks();
        const auto ghosts = owner_.edits_.ghosts();
        const auto leaves = [&](engine::ClipId clip) {
            return !owner_.edits_.dragging_copies()
                   && std::ranges::find(ghosts, clip, &TimelineEditor::Ghost::clip) != ghosts.end();
        };
        for (const SeenRow& row : in_sight()) {
            if (!row.bounds.intersects(g.getClipBounds())) {
                continue;
            }
            g.setColour(parts::to_juce(look::well));
            g.fillRect(row.bounds);
            g.setColour(parts::to_juce(look::line));
            for (const layout::Mark& mark : marks) {
                g.fillRect(static_cast<float>(mark.x), static_cast<float>(row.bounds.getY()),
                           1.0F, static_cast<float>(row.bounds.getHeight()));
            }
            for (TimelineModel::ClipView clip : row.clips) {
                const auto area = bounds_of(clip, row.bounds.reduced(0, 2));
                if (!area.expanded(3, 0).intersects(g.getClipBounds().toFloat())) {
                    continue;
                }
                as_held(clip);
                const bool faint = leaves(clip.id);
                if (faint) {
                    g.beginTransparencyLayer(0.35F);
                }
                paint_clip(g, area, clip, row.colour);
                if (faint) {
                    g.endTransparencyLayer();
                } else if (owner_.edits_.is_selected(clip.id)) {
                    paint_selected(g, area);
                }
                if (!faint && (over_ == clip.id || owner_.edits_.is_selected(clip.id))) {
                    paint_handles(g, clip, area);
                }
            }
            for (std::size_t n = 0; n < row.members.size(); ++n) {
                paint_member(g, row, n);
            }
        }
        for (const RecordModel::Growing& one : growing_) {
            paint_growing(g, one);
        }
        for (const TimelineEditor::Ghost& ghost : ghosts) {
            paint_ghost(g, ghost);
        }
        for (const TimelineEditor::Landing& landing : landings_) {
            if (const auto row = row_of(landing.track)) {
                const auto area = span_of(landing.start, landing.end,
                                          bounds_of_row(*row).reduced(0, 2));
                g.setColour(parts::to_juce(owner_.rows_[*row].colour).withAlpha(0.5F));
                g.fillRect(area);
                paint_selected(g, area);
                g.setFont(parts::font());
                g.drawText(utf8(landing.name), area.reduced(6.0F, 2.0F),
                           juce::Justification::topLeft, true);
            }
        }
        if (const auto time = time_bounds()) {
            g.setColour(parts::to_juce(look::ink).withAlpha(0.2F));
            g.fillRect(*time);
            g.setColour(parts::to_juce(look::ink));
            g.fillRect(time->withWidth(1));
            g.fillRect(time->withLeft(time->getRight() - 1));
        }
        if (hold_ == Hold::rectangle) {
            g.setColour(parts::to_juce(look::ink).withAlpha(0.12F));
            g.fillRect(rectangle());
            g.setColour(parts::to_juce(look::ink));
            g.drawRect(rectangle(), 1);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        for (const SeenRow& row : in_sight()) {
            for (TimelineModel::ClipView clip : row.clips) {
                as_held(clip);
                juce::StringArray says{clip.midi ? "notes" : "audio"};
                if (!clip.active) {
                    says.add("off");
                }
                if (clip.offline) {
                    says.add("missing");
                }
                if (clip.frozen) {
                    says.add("frozen");
                }
                if (clip.reversed) {
                    says.add("reversed");
                }
                if (clip.with_grid) {
                    says.add("waits, as its track is with the Grid");
                }
                for (const TimelineModel::ClipView::Gap& lost : clip.gaps) {
                    says.add(gap_text(lost));
                }
                says.add("at " + text_of(clip.start, owner_.now_.song));
                const auto lasts = [&](double ticks) {
                    return utf8(clip_region::format_length(static_cast<Tick>(std::llround(ticks)),
                                                           owner_.now_.signature));
                };
                if (clip.crossfade_out) {
                    says.add("crossfades into the next over "
                             + lasts(2.0 * static_cast<double>(clip.crossfade_out->reach)));
                }
                if (const auto handles = handles_of(clip, bounds_of(clip, row.bounds.reduced(0, 2)))) {
                    for (const bool at_end : {false, true}) {
                        const double ticks = (at_end ? clip.fade_out : clip.fade_in).ticks;
                        if (ticks > 0.0) {
                            says.add((at_end ? "fades out over " : "fades in over ") + lasts(ticks));
                        }
                        parts.push_back(
                            {.role = "fade",
                             .name = utf8(clip.name) + (at_end ? ", fade out" : ", fade in"),
                             .value = ticks > 0.0 ? lasts(ticks) : juce::String("none"),
                             .bounds = (at_end ? handles->second : handles->first)
                                           .getSmallestIntegerContainer()});
                    }
                }
                parts.push_back({.role = "clip", .name = utf8(clip.name),
                                 .value = says.joinIntoString(", "),
                                 .bounds = bounds_of(clip, row.bounds.reduced(0, 2))
                                               .getSmallestIntegerContainer()
                                               .getIntersection(getLocalBounds()),
                                 .colour = parts::to_juce(clip.colour.value_or(row.colour)),
                                 .selected = owner_.edits_.is_selected(clip.id),
                                 .on = clip.plays});
            }
        }
        for (const RecordModel::Growing& one : growing_) {
            if (const auto row = row_of(one.track)) {
                juce::StringArray says{one.midi ? "notes" : "audio", "records", length_of(one)};
                for (const Tick lost : one.gaps) {
                    says.add("a dropout at " + text_of(lost, owner_.now_.song));
                }
                parts.push_back({.role = "clip",
                                 .name = owner_.rows_[*row].name + ", recording",
                                 .value = says.joinIntoString(", "),
                                 .bounds = bounds_of(one, *row)
                                               .getSmallestIntegerContainer()
                                               .getIntersection(getLocalBounds()),
                                 .on = true});
            }
        }
        if (const auto time = time_bounds()) {
            const engine::TempoMap& song = owner_.now_.song;
            const auto& span = *owner_.edits_.time();
            parts.push_back({.role = "time selection", .name = "Time selection",
                             .value = text_of(span.from, song) + " to "
                                      + text_of(span.to, song),
                             .bounds = *time});
        }
        for (const TimelineEditor::Landing& landing : landings_) {
            if (const auto row = row_of(landing.track)) {
                parts.push_back({.role = "landing", .name = owner_.rows_[*row].name,
                                 .value = text_of(landing.start, owner_.now_.song) + " to "
                                          + text_of(landing.end, owner_.now_.song),
                                 .bounds = span_of(landing.start, landing.end, bounds_of_row(*row))
                                               .getSmallestIntegerContainer()});
            }
        }
        for (const TimelineEditor::Ghost& ghost : owner_.edits_.ghosts()) {
            if (const auto row = row_of(ghost.track)) {
                parts.push_back({.role = "landing", .name = owner_.rows_[*row].name,
                                 .value = text_of(ghost.start, owner_.now_.song) + " to "
                                          + text_of(ghost.end, owner_.now_.song),
                                 .bounds = span_of(ghost.start, ghost.end, bounds_of_row(*row))
                                               .getSmallestIntegerContainer()});
            }
        }
        return parts;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        grabKeyboardFocus();
        const auto place = place_at(event.getPosition());
        if (event.getNumberOfClicks() == 1) {
            // The first click of two lets go of it.
            time_before_ = owner_.edits_.time();
        }
        pressed_ = place;
        hold_ = Hold::none;
        if (!place.row) {
            owner_.edits_.clear_selection();
            repaint();
            return;
        }
        const engine::TrackId track = owner_.rows_[*place.row].track;
        const bool more = event.mods.isCommandDown() || event.mods.isShiftDown();
        if (event.mods.isPopupMenu()) {
            if (place.clip && !owner_.edits_.is_selected(*place.clip)) {
                owner_.edits_.select(*place.clip);
                repaint();
            }
            if (place.clip) {
                owner_.select(track, {});
                if (owner_.on_clip_menu) {
                    owner_.on_clip_menu();
                }
            } else {
                owner_.select(track, event.mods);
            }
            return;
        }
        hold_ = Hold::pressed;
        beginDragAutoRepeat(40); // so that it goes on past the edges
        if (!more) {
            owner_.select(track, {});
            if (!place.clip) {
                owner_.edits_.clear_selection();
            } else if (!owner_.edits_.is_selected(*place.clip)) {
                owner_.edits_.select(*place.clip);
            }
        }
        repaint();
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        const Place place = place_at(event.getPosition());
        if (place.clip != over_) {
            over_ = place.clip; // which shows its handles
            repaint();
        }
        setMouseCursor(!place.row          ? juce::MouseCursor::NormalCursor
                       : place.fade        ? juce::MouseCursor::PointingHandCursor
                       : !place.upper      ? juce::MouseCursor::IBeamCursor
                       : !place.clip       ? juce::MouseCursor::NormalCursor
                       : place.grip == TimelineEditor::Grip::move
                           ? juce::MouseCursor::DraggingHandCursor
                           : juce::MouseCursor::LeftRightResizeCursor);
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        if (over_) {
            over_.reset();
            repaint();
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (hold_ == Hold::none) {
            return;
        }
        if (hold_ == Hold::pressed) {
            if (event.getDistanceFromDragStart() < 3) {
                return;
            }
            begin(event);
            if (hold_ == Hold::none) {
                return;
            }
        }
        if (hold_ == Hold::clips && !carried_.rows.empty() && owner_.on_carry
            && owner_.on_carry(Carry::over, event.getScreenPosition(), carried_, false)) {
            return; // over the Grid
        }
        scroll_with(event.getPosition());
        const Tick to = owner_.tick_at_x(event.x);
        const std::size_t row = row_near(event.y);
        const auto& sight = owner_.look_.sight;
        const bool free = event.mods.isAltDown();
        switch (hold_) {
        case Hold::clips:
            owner_.edits_.drag(to, static_cast<int>(row) - static_cast<int>(*pressed_.row),
                               event.mods.isCommandDown(), free, sight);
            if (!owner_.edits_.dragging()) {
                hold_ = Hold::none; // the clip has gone
            }
            break;
        case Hold::fade:
            owner_.edits_.drag_fade(to, free, sight);
            if (!owner_.edits_.held_fade()) {
                hold_ = Hold::none;
            }
            break;
        case Hold::time: {
            const auto edge = [&](Tick tick) {
                return free ? tick : owner_.edits_.snapped(tick, sight);
            };
            owner_.edits_.select_time(edge(pressed_.tick), edge(to), *pressed_.row, row);
            break;
        }
        case Hold::rectangle:
            to_ = {to, event.y + owner_.scroll_y_};
            break;
        case Hold::none:
        case Hold::pressed: break;
        }
        repaint();
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        const Hold held = std::exchange(hold_, Hold::none);
        if (held == Hold::pressed) {
            clicked(event.mods);
        } else if (held == Hold::clips) {
            if (!carried_.rows.empty() && owner_.on_carry
                && owner_.on_carry(Carry::drop, event.getScreenPosition(), carried_, false)) {
                owner_.edits_.cancel_drag();
            } else {
                owner_.say(owner_.edits_.finish_drag());
            }
        } else if (held == Hold::fade) {
            owner_.say(owner_.edits_.finish_fade());
        } else if (held == Hold::rectangle) {
            owner_.edits_.select_within(std::min(pressed_.tick, to_.x), std::max(pressed_.tick, to_.x),
                                        row_near(pressed_.y - owner_.scroll_y_),
                                        row_near(static_cast<int>(to_.y) - owner_.scroll_y_),
                                        event.mods.isCommandDown() || event.mods.isShiftDown());
        }
        keys_.to_selected();
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        const Place place = place_at(event.getPosition());
        if (!place.row || place.clip || event.mods.isPopupMenu()) {
            return;
        }
        const engine::TrackId track = owner_.rows_[*place.row].track;
        const bool in_time = time_before_ && place.tick >= time_before_->from
                             && place.tick < time_before_->to
                             && std::ranges::find(time_before_->tracks, track)
                                    != time_before_->tracks.end();
        owner_.say(owner_.edits_.add_clip(track, place.tick,
                                          in_time ? time_before_ : std::nullopt,
                                          owner_.look_.sight));
        hold_ = Hold::none; // the button is still down
        repaint();
    }

    // Where things from elsewhere would land, at a place of this view.
    void show_landings(std::vector<TimelineEditor::Landing> landings)
    {
        if (landings != landings_) {
            landings_ = std::move(landings);
            repaint();
        }
    }
    struct Drop {
        engine::TrackId track{};
        Tick at = 0;
    };
    // Under the last row it is still that.
    [[nodiscard]] std::optional<Drop> drop_at(juce::Point<int> at, bool free) const
    {
        if (!getLocalBounds().contains(at) || owner_.rows_.empty()) {
            return std::nullopt;
        }
        const Tick tick = std::max<Tick>(owner_.tick_at_x(at.x), 0);
        return Drop{owner_.rows_[row_near(at.y)].track,
                    free ? tick : owner_.edits_.snapped(tick, owner_.look_.sight)};
    }

    // Whether the mouse holds something, which the view is not to move under.
    [[nodiscard]] bool held() const { return hold_ != Hold::none; }

    bool keyPressed(const juce::KeyPress& key) override
    {
        TimelineEditor& edits = owner_.edits_;
        if (key == juce::KeyPress::escapeKey) {
            if (hold_ != Hold::none) {
                hold_ = Hold::none;
                edits.cancel_drag();
                edits.cancel_fade();
                if (owner_.on_carry) {
                    (void)owner_.on_carry(Carry::leave, {}, carried_, false);
                }
            } else if (edits.anything_selected()) {
                edits.clear_selection();
                key_time_.reset();
            } else {
                return false;
            }
            repaint();
            return true;
        }
        const auto arrow = arrow_of(key);
        const auto mods = key.getModifiers();
        const bool alt = alt_held(key);
        if (hold_ == Hold::none && edits.clips().empty() && !mods.isCommandDown() && !alt) {
            if (key.isKeyCode(juce::KeyPress::returnKey) && edits.time()) {
                make_clip_in_time();
                return true;
            }
            if (arrow && mods.isShiftDown()) {
                select_time_by(*arrow);
                return true;
            }
            if (arrow && keys_.part()) {
                go_to_next(*arrow);
                return true;
            }
        }
        if (hold_ != Hold::none || !arrow || mods.isCommandDown() || edits.clips().empty()) {
            return hold_ != Hold::none || keys_.key_pressed(key);
        }
        const auto& sight = owner_.look_.sight;
        if (!mods.isShiftDown() && !alt) {
            owner_.say(edits.move_by(arrow->x, arrow->y, sight));
        } else if (arrow->x != 0) {
            const auto grip = !mods.isShiftDown() ? TimelineEditor::Grip::slip
                              : alt               ? TimelineEditor::Grip::start
                                                  : TimelineEditor::Grip::end;
            owner_.say(edits.change_by(grip, arrow->x, sight));
        }
        keys_.to_selected();
        key_mouse::keys_went();
        if (auto* const handler = getAccessibilityHandler()) {
            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        }
        repaint();
        return true;
    }
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override
    {
        return keys_.bounds();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return handler_for_parts(*this, [this] { return told(); });
    }
    // Puts the keys on the clip, if it is in sight.
    void keys_to(engine::ClipId clip)
    {
        for (const SeenRow& row : in_sight()) {
            for (const TimelineModel::ClipView& each : row.clips) {
                if (each.id == clip) {
                    PaintedPart part;
                    part.role = "clip";
                    part.name = utf8(each.name);
                    part.bounds = seen_bounds(each, row);
                    keys_.to(part);
                    return;
                }
            }
        }
    }

private:
    enum class Hold {
        none,
        pressed, // and not moved yet
        clips,
        fade,
        rectangle,
        time,
    };
    // What is under the mouse.
    struct Place {
        std::optional<std::size_t> row{};
        std::optional<engine::ClipId> clip{};
        TimelineEditor::Grip grip = TimelineEditor::Grip::move;
        std::optional<bool> fade{}; // on a handle, and whether that at the end
        bool upper = true; // of the row
        Tick tick = 0;
        int y = 0; // from the top of all rows
    };

    [[nodiscard]] Place place_at(juce::Point<int> at) const
    {
        Place place{.tick = owner_.tick_at_x(at.x), .y = at.y + owner_.scroll_y_};
        const auto row = owner_.heights_.at(place.y);
        if (!row || *row >= owner_.rows_.size()) {
            return place;
        }
        place.row = row;
        const auto bounds = bounds_of_row(*row);
        // The middle belongs to it, for the keys go there.
        place.upper = at.y <= bounds.getY() + bounds.getHeight() * 55 / 100;
        const auto x = static_cast<float>(at.x);
        const auto from = owner_.tick_at_x(at.x - layout::least_clip_width);
        for (const auto& clip : owner_.model_.clips(owner_.rows_[*row].position, from,
                                                    owner_.tick_at_x(at.x + 1) + 1)) {
            const auto area = bounds_of(clip, bounds);
            if (x < area.getX() || x > area.getRight()) {
                continue;
            }
            place.clip = clip.id;
            const float reach = std::min(static_cast<float>(edge_reach), area.getWidth() / 4.0F);
            place.grip = x < area.getX() + reach        ? TimelineEditor::Grip::start
                         : x >= area.getRight() - reach ? TimelineEditor::Grip::end
                                                        : TimelineEditor::Grip::move;
            place.fade.reset();
            if (const auto handles = handles_of(clip, bounds_of(clip, bounds.reduced(0, 2)))) {
                const auto from_start = std::abs(handles->first.getCentreX() - x);
                const auto from_end = std::abs(handles->second.getCentreX() - x);
                const bool at_end = from_end < from_start;
                const auto& handle = at_end ? handles->second : handles->first;
                if (handle.expanded(2.0F).contains(at.toFloat())) {
                    place.fade = at_end;
                }
            }
        }
        return place;
    }
    // The handles of the fades of an audio clip, at its upper corners or where the fades end;
    // none on a narrow one.
    [[nodiscard]] std::optional<std::pair<juce::Rectangle<float>, juce::Rectangle<float>>>
    handles_of(const TimelineModel::ClipView& clip, juce::Rectangle<float> area) const
    {
        constexpr float size = 8.0F;
        if (clip.midi || area.getWidth() < 5.0F * size) {
            return std::nullopt;
        }
        const double per_tick = 1.0 / owner_.look_.sight.ticks_in(1.0);
        const auto at = [&](double ticks) {
            return std::max(static_cast<float>(ticks * per_tick) - size / 2.0F, 0.0F);
        };
        const juce::Rectangle<float> corner(area.getX(), area.getY(), size, size);
        return std::pair{corner.translated(at(clip.fade_in.ticks), 0.0F),
                         corner.withRightX(area.getRight())
                             .translated(-at(clip.fade_out.ticks), 0.0F)};
    }
    // As it would be when what is dragged is let go of.
    void as_held(TimelineModel::ClipView& clip) const
    {
        const auto& held = owner_.edits_.held_fade();
        if (held && held->clip == clip.id) {
            (held->at_end ? clip.fade_out : clip.fade_in).ticks = held->ticks;
            if (held->ticks > 0.0) {
                (held->at_end ? clip.crossfade_out : clip.crossfade_in).reset();
            }
        }
    }
    void paint_handles(juce::Graphics& g, const TimelineModel::ClipView& clip,
                       juce::Rectangle<float> area) const
    {
        if (const auto handles = handles_of(clip, area)) {
            for (const auto& handle : {handles->first, handles->second}) {
                g.setColour(parts::to_juce(look::ground));
                g.fillEllipse(handle);
                g.setColour(parts::to_juce(look::ink));
                g.fillEllipse(handle.reduced(1.0F));
            }
        }
    }
    [[nodiscard]] juce::Rectangle<int> bounds_of_row(std::size_t row) const
    {
        return {0, owner_.heights_.y(row) - owner_.scroll_y_, getWidth(),
                owner_.heights_.height(row)};
    }
    [[nodiscard]] std::optional<std::size_t> row_of(engine::TrackId track) const
    {
        const auto row = std::ranges::find(owner_.rows_, track, &Row::track);
        return row != owner_.rows_.end() && owner_.heights_.count() == owner_.rows_.size()
                   ? std::optional(static_cast<std::size_t>(row - owner_.rows_.begin()))
                   : std::nullopt;
    }
    // Under the last there is still the last.
    [[nodiscard]] std::size_t row_near(int y) const
    {
        const std::size_t last = std::max<std::size_t>(owner_.rows_.size(), 1) - 1;
        y += owner_.scroll_y_;
        return y < 0 ? 0 : std::min(owner_.heights_.at(y).value_or(last), last);
    }

    // The mouse was moved while held.
    void begin(const juce::MouseEvent& event)
    {
        if (!pressed_.upper) {
            hold_ = Hold::time;
            return;
        }
        if (!pressed_.clip) {
            to_ = {pressed_.tick, pressed_.y};
            hold_ = Hold::rectangle;
            return;
        }
        if (pressed_.fade) {
            owner_.edits_.begin_fade(*pressed_.clip, *pressed_.fade);
            hold_ = owner_.edits_.held_fade() ? Hold::fade : Hold::none;
            return;
        }
        const bool slides =
            event.mods.isShiftDown() && pressed_.grip == TimelineEditor::Grip::move;
        owner_.edits_.begin_drag(*pressed_.clip,
                                 slides ? TimelineEditor::Grip::slip : pressed_.grip,
                                 pressed_.tick);
        hold_ = owner_.edits_.dragging() ? Hold::clips : Hold::none;
        carried_ = pressed_.grip == TimelineEditor::Grip::move && !slides
                       ? owner_.edits_.copied()
                       : CopiedClips{};
    }
    // It was not.
    void clicked(juce::ModifierKeys with)
    {
        if (!pressed_.row) {
            return;
        }
        if (!pressed_.clip) {
            if (with.isCommandDown() || with.isShiftDown()) {
                owner_.select(owner_.rows_[std::min(*pressed_.row, owner_.rows_.size() - 1)].track,
                              with);
            }
        } else if (with.isCommandDown()) {
            owner_.edits_.select(*pressed_.clip, true);
        } else if (with.isShiftDown()) {
            owner_.edits_.select_up_to(*pressed_.clip);
        } else {
            owner_.edits_.select(*pressed_.clip);
        }
    }
    // Past an edge the view goes along, faster further out.
    void scroll_with(juce::Point<int> at)
    {
        const int across = at.x < 0 ? at.x : std::max(at.x - getWidth(), 0);
        const int down = at.y < 0 ? at.y : std::max(at.y - getHeight(), 0);
        if (across != 0) {
            owner_.set_sight(layout::scrolled(owner_.look_.sight, std::clamp(across, -60, 60)),
                             true);
        }
        if (down != 0) {
            owner_.set_scroll(owner_.scroll_y_ + std::clamp(down, -20, 20));
        }
    }

    [[nodiscard]] juce::Rectangle<int> rectangle() const
    {
        const auto x = [this](Tick tick) {
            return static_cast<int>(std::lround(std::clamp(
                owner_.look_.sight.x_of(static_cast<double>(tick)), -1.0e6, 1.0e6)));
        };
        return juce::Rectangle<int>::leftTopRightBottom(
            std::min(x(pressed_.tick), x(to_.x)),
            std::min(pressed_.y, static_cast<int>(to_.y)) - owner_.scroll_y_,
            std::max(x(pressed_.tick), x(to_.x)) + 1,
            std::max(pressed_.y, static_cast<int>(to_.y)) - owner_.scroll_y_ + 1);
    }
    [[nodiscard]] std::optional<juce::Rectangle<int>> time_bounds() const
    {
        const auto& time = owner_.edits_.time();
        if (!time) {
            return std::nullopt;
        }
        std::optional<juce::Rectangle<int>> all;
        for (std::size_t n = 0; n < owner_.rows_.size() && n < owner_.heights_.count(); ++n) {
            const Row& row = owner_.rows_[n];
            const auto in = [&](engine::TrackId track) {
                return std::ranges::find(time->tracks, track) != time->tracks.end();
            };
            if (in(row.track)
                || (row.folded && std::ranges::any_of(row.holds, [&](std::size_t track) {
                        return in(owner_.grid_.track_id(track));
                    }))) {
                const auto area = span_of(time->from, time->to, bounds_of_row(n))
                                      .getSmallestIntegerContainer();
                all = all ? all->getUnion(area) : area;
            }
        }
        return all;
    }
    static void paint_selected(juce::Graphics& g, juce::Rectangle<float> area)
    {
        g.setColour(parts::to_juce(look::ink));
        g.drawRect(area.expanded(1.0F), 2.0F);
    }
    // Where a clip would land, as it will look there.
    void paint_ghost(juce::Graphics& g, const TimelineEditor::Ghost& ghost) const
    {
        const auto row = row_of(ghost.track);
        const auto from = owner_.grid_.track_position(ghost.from);
        if (!row || !from) {
            return;
        }
        const auto there =
            owner_.model_.clips(*from, ghost.from_start, ghost.from_start + 1);
        const auto clip = std::ranges::find(there, ghost.clip, &TimelineModel::ClipView::id);
        if (clip == there.end()) {
            return;
        }
        TimelineModel::ClipView landing = *clip;
        landing.start = ghost.start;
        landing.end = ghost.end;
        landing.comes_round.clear();
        const auto area = bounds_of(landing, bounds_of_row(*row).reduced(0, 2));
        paint_clip(g, area, landing, owner_.rows_[*row].colour, ghost.slid);
        paint_selected(g, area);
    }

    struct SeenRow {
        std::size_t row = 0; // of the view's
        juce::Rectangle<int> bounds;
        engine::Colour colour{};
        std::vector<TimelineModel::ClipView> clips{};
        struct Member {
            engine::Colour colour{};
            std::vector<TimelineModel::ClipView> clips{};
            friend bool operator==(const Member&, const Member&) = default;
        };
        std::vector<Member> members{}; // of a Group
        friend bool operator==(const SeenRow&, const SeenRow&) = default;
    };

    [[nodiscard]] std::vector<SeenRow> in_sight() const
    {
        std::vector<SeenRow> seen;
        const auto from = static_cast<Tick>(owner_.look_.sight.first);
        const auto to = static_cast<Tick>(owner_.look_.sight.tick_at(getWidth())) + 1;
        for (std::size_t n = 0; n < owner_.rows_.size() && n < owner_.heights_.count(); ++n) {
            const juce::Rectangle<int> bounds(0, owner_.heights_.y(n) - owner_.scroll_y_,
                                              getWidth(), owner_.heights_.height(n));
            if (!bounds.intersects(getLocalBounds())) {
                continue;
            }
            const Row& row = owner_.rows_[n];
            SeenRow& now = seen.emplace_back();
            now.row = n;
            now.bounds = bounds;
            now.colour = row.colour;
            now.clips = owner_.model_.clips(row.position, from, to);
            for (const std::size_t track : row.holds) {
                now.members.push_back({owner_.grid_.track_colour(track).value_or(look::muted),
                                       owner_.model_.clips(track, from, to)});
            }
        }
        return seen;
    }

    [[nodiscard]] juce::Rectangle<int> seen_bounds(const TimelineModel::ClipView& clip,
                                                   const SeenRow& row) const
    {
        return bounds_of(clip, row.bounds.reduced(0, 2))
            .getSmallestIntegerContainer()
            .getIntersection(getLocalBounds());
    }
    // The clip that the keys are on, and its row.
    struct AtKeys {
        std::size_t row = 0;
        TimelineModel::ClipView clip;
    };
    [[nodiscard]] std::optional<AtKeys> at_keys() const
    {
        const auto part = keys_.part();
        if (!part) {
            return std::nullopt;
        }
        for (const SeenRow& row : in_sight()) {
            for (const TimelineModel::ClipView& clip : row.clips) {
                if (utf8(clip.name) == part->name && seen_bounds(clip, row) == part->bounds) {
                    return AtKeys{row.row, clip};
                }
            }
        }
        return std::nullopt;
    }
    // What a screen reader says (UI-138): the time selection, or the clip with its track and
    // how long it is.
    [[nodiscard]] juce::String told() const
    {
        const engine::TempoMap& song = owner_.now_.song;
        if (const auto& time = owner_.edits_.time()) {
            juce::StringArray tracks;
            for (const Row& row : owner_.rows_) {
                if (std::ranges::find(time->tracks, row.track) != time->tracks.end()) {
                    tracks.add(row.name);
                }
            }
            return "Time selection, " + tracks.joinIntoString(", ") + ": "
                   + text_of(time->from, song) + " to " + text_of(time->to, song);
        }
        const auto at = at_keys();
        if (!at) {
            return keys_.told();
        }
        return keys_.told() + ", on " + owner_.rows_[at->row].name + ", "
               + utf8(clip_region::format_length(at->clip.end - at->clip.start,
                                                 owner_.now_.signature))
               + " long";
    }
    // To the next clip of the row, or to the nearest of the next row that has any, in sight or
    // not (UI-138).
    void go_to_next(juce::Point<int> way)
    {
        const auto from = at_keys();
        if (!from) {
            return;
        }
        const auto all = [this](std::size_t row) {
            return owner_.model_.clips(owner_.rows_[row].position, 0, owner_.last_tick() + 1);
        };
        std::optional<TimelineModel::ClipView> to;
        std::size_t row = from->row;
        if (way.x != 0) {
            const auto clips = all(row);
            const auto now = std::ranges::find(clips, from->clip.id, &TimelineModel::ClipView::id);
            if (now != clips.end() && (way.x > 0 ? now + 1 != clips.end() : now != clips.begin())) {
                to = *(now + way.x);
            }
        } else {
            while (!to && (way.y > 0 ? row + 1 < owner_.rows_.size() : row > 0)) {
                row = way.y > 0 ? row + 1 : row - 1;
                Tick least = std::numeric_limits<Tick>::max();
                for (TimelineModel::ClipView& clip : all(row)) {
                    const Tick away = clip.start > from->clip.start ? clip.start - from->clip.start
                                      : clip.end > from->clip.start ? 0
                                                                    : from->clip.start - clip.end;
                    if (away < least) {
                        least = away;
                        to = std::move(clip);
                    }
                }
            }
        }
        if (to) {
            owner_.reveal(owner_.rows_[row].position);
            const double left = owner_.look_.sight.x_of(static_cast<double>(to->start));
            const double right = owner_.look_.sight.x_of(static_cast<double>(to->end));
            if (right <= 0.0 || left >= getWidth() - 1.0) {
                owner_.set_sight(layout::following(owner_.look_.sight, to->start,
                                                   owner_.time_width()),
                                 true);
            }
            keys_to(to->id);
        }
        repaint();
    }
    // The end of the time selection moves by a step, or to the next row: from the position on
    // the selected track, where there is none yet.
    void select_time_by(juce::Point<int> way)
    {
        const auto& time = owner_.edits_.time();
        if (!time || !key_time_ || key_time_->seen != *time) {
            const auto selected = std::ranges::find_if(owner_.rows_, [&time](const Row& row) {
                return time && !time->tracks.empty() ? row.track == time->tracks.front()
                                                     : row.selected;
            });
            if (owner_.rows_.empty()) {
                return;
            }
            const auto row = selected != owner_.rows_.end()
                                 ? static_cast<std::size_t>(selected - owner_.rows_.begin())
                                 : 0;
            const Tick at = owner_.edits_.to_line(owner_.now_.position, owner_.look_.sight);
            key_time_ = KeyTime{.from = time ? time->from : at,
                                .to = time ? time->to : at,
                                .row = row,
                                .other_row = row + (time && !time->tracks.empty()
                                                        ? time->tracks.size() - 1
                                                        : 0),
                                .seen = {}};
        }
        KeyTime& keys = *key_time_;
        const Tick step = owner_.edits_.step(owner_.look_.sight);
        keys.to = std::max<Tick>(keys.to + way.x * step, 0);
        if (keys.to == keys.from) { // over nothing: on to the other side, or a first step
            keys.to = std::max<Tick>(keys.from + (way.x != 0 ? way.x : 1) * step, 0);
        }
        const auto last = static_cast<int>(owner_.rows_.size()) - 1;
        keys.other_row = static_cast<std::size_t>(
            std::clamp(static_cast<int>(keys.other_row) + way.y, 0, std::max(last, 0)));
        owner_.edits_.select_time(keys.from, keys.to, keys.row, keys.other_row);
        if (!time) {
            key_time_.reset();
            return;
        }
        keys.seen = *time;
        owner_.reveal(owner_.rows_[keys.other_row].position);
        const double x = owner_.look_.sight.x_of(static_cast<double>(keys.to));
        if (x < 0.0 || x > owner_.time_width()) {
            owner_.set_sight(layout::following(owner_.look_.sight, keys.to, owner_.time_width()),
                             true);
        }
        tell();
        repaint();
    }
    // An empty clip as long as the time selected, on the first MIDI Track in it.
    void make_clip_in_time()
    {
        const auto time = owner_.edits_.time();
        if (!time) {
            return;
        }
        for (const engine::TrackId track : time->tracks) {
            const auto at = owner_.grid_.track_position(track);
            if (at && owner_.grid_.is_midi_track(*at)) {
                owner_.say(owner_.edits_.add_clip(track, time->from, time, owner_.look_.sight));
                keys_.to_selected();
                key_time_.reset();
                tell();
                repaint();
                return;
            }
        }
        owner_.say("Only a MIDI Track can have an empty clip.");
    }
    void tell()
    {
        key_mouse::keys_went();
        if (auto* const handler = getAccessibilityHandler()) {
            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        }
    }

    // A time selection made with the keys: its end moves, and may come before its start.
    struct KeyTime {
        Tick from = 0;
        Tick to = 0;
        std::size_t row = 0;
        std::size_t other_row = 0;
        TimelineEditor::TimeSelection seen{}; // what came of it
    };
    std::optional<KeyTime> key_time_;

    [[nodiscard]] bool still_read(const SeenRow& row) const
    {
        return std::ranges::any_of(row.clips, [this](const TimelineModel::ClipView& clip) {
            return !clip.midi && !clip.offline && !owner_.model_.sound_complete(clip.id);
        });
    }

    [[nodiscard]] juce::Rectangle<float> bounds_of(const TimelineModel::ClipView& clip,
                                                   juce::Rectangle<int> row) const
    {
        return span_of(clip.start, clip.end, row);
    }
    [[nodiscard]] juce::Rectangle<float> span_of(Tick start, Tick end,
                                                 juce::Rectangle<int> row) const
    {
        const auto& sight = owner_.look_.sight;
        const double left = std::max(sight.x_of(static_cast<double>(start)), -1.0e6);
        const double right = std::min(sight.x_of(static_cast<double>(end)), 1.0e6);
        const double wide = std::max<double>(right - left - 1.0, layout::least_clip_width);
        return {static_cast<float>(left), static_cast<float>(row.getY()),
                static_cast<float>(wide), static_cast<float>(row.getHeight())};
    }

    void paint_clip(juce::Graphics& g, juce::Rectangle<float> area,
                    const TimelineModel::ClipView& clip, engine::Colour colour,
                    Tick slid = 0) const
    {
        parts::TimelineClipPicture picture{.clip = clip, .colour = clip.colour.value_or(colour),
                                           .large = owner_.large(),
                                           .per_tick = 1.0 / owner_.look_.sight.ticks_in(1.0)};
        const auto& sight = owner_.look_.sight;
        double last = -1.0e9;
        for (const Tick round : clip.comes_round) {
            // Closer than this they would be a bar.
            if (const double x = sight.x_of(static_cast<double>(round)); x - last >= 10.0) {
                picture.rounds.push_back(static_cast<float>(x));
                last = x;
            }
        }
        for (const TimelineModel::ClipView::Gap& lost : clip.gaps) {
            picture.gaps.push_back(static_cast<float>(sight.x_of(static_cast<double>(lost.at))));
        }
        parts::paint_timeline_clip(
            g, area, getLocalBounds().toFloat(), picture,
            [&](juce::Rectangle<float> inside) { paint_contents(g, inside, clip, slid); });
    }

    // ---- What is recorded (UI-144) -------------------------------------------------------

    void repaint_growing()
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - growing_at_ < 60.0) {
            return;
        }
        growing_at_ = now;
        std::vector<RecordModel::Growing> grown = owner_.recorder_.growing();
        if (grown.empty() && growing_.empty()) {
            return;
        }
        const auto tell = [this](const std::vector<RecordModel::Growing>& all) {
            for (const RecordModel::Growing& one : all) {
                if (const auto row = row_of(one.track)) {
                    repaint(bounds_of(one, *row).getSmallestIntegerContainer().expanded(2));
                }
            }
        };
        tell(growing_);
        growing_ = std::move(grown);
        tell(growing_);
    }

    [[nodiscard]] juce::Rectangle<float> bounds_of(const RecordModel::Growing& one,
                                                   std::size_t row) const
    {
        return span_of(one.from, one.until, bounds_of_row(row).reduced(0, 2));
    }

    [[nodiscard]] juce::String length_of(const RecordModel::Growing& one) const
    {
        const Tick bars = (one.until - one.from) / owner_.now_.signature.ticks_per_bar();
        return bars == 1 ? juce::String("1 bar") : juce::String(bars) + " bars";
    }

    void paint_growing(juce::Graphics& g, const RecordModel::Growing& one) const
    {
        const auto row = row_of(one.track);
        if (!row) {
            return;
        }
        const auto area = bounds_of(one, *row);
        const auto shown = area.getIntersection(g.getClipBounds().toFloat());
        if (shown.isEmpty()) {
            return;
        }
        const layout::Sight& sight = owner_.look_.sight;
        if (!one.adds) { // else the clip it goes into can be seen under it
            g.setColour(parts::to_juce(look::ground));
            g.fillRect(area);
        }
        const float band = std::min(owner_.large() ? 28.0F : 17.0F, area.getHeight());
        g.setColour(parts::to_juce(owner_.rows_[*row].colour));
        const auto inside = area.withTrimmedTop(band).reduced(1.0F, 3.0F);
        if (inside.getHeight() >= 6.0F) {
            juce::RectangleList<float> marks;
            if (one.midi) {
                const auto range = std::ranges::minmax_element(one.notes, {},
                                                               &engine::MidiNote::pitch);
                const float thick = std::min(3.0F, inside.getHeight() / 6.0F);
                for (const engine::MidiNote& note : one.notes) {
                    const int span = range.max->pitch - range.min->pitch;
                    const float high =
                        span == 0 ? 0.5F
                                  : static_cast<float>(note.pitch - range.min->pitch)
                                        / static_cast<float>(span);
                    const auto x = static_cast<float>(
                        sight.x_of(static_cast<double>(one.from + note.start)));
                    const auto end = static_cast<float>(
                        sight.x_of(static_cast<double>(one.from + note.start + note.length)));
                    marks.addWithoutMerging(
                        {x + 1.0F, inside.getY() + (1.0F - high) * (inside.getHeight() - thick),
                         std::max(end - x - 1.0F, 1.0F), thick});
                }
            } else {
                const auto wide = shown.getSmallestIntegerContainer();
                const auto peaks = one.peaks(sight.tick_at(wide.getX()), sight.ticks_in(1.0),
                                             static_cast<std::size_t>(wide.getWidth()));
                const float half = inside.getHeight() / 2.0F;
                for (std::size_t n = 0; n < peaks.size(); ++n) {
                    const float up = std::max(std::clamp(peaks[n].max, 0.0F, 1.0F) * half, 0.5F);
                    const float down = std::max(std::clamp(-peaks[n].min, 0.0F, 1.0F) * half, 0.5F);
                    marks.addWithoutMerging({static_cast<float>(wide.getX()) + static_cast<float>(n),
                                             inside.getCentreY() - up, 1.0F, up + down});
                }
            }
            const juce::Graphics::ScopedSaveState saved(g);
            g.reduceClipRegion(inside.getSmallestIntegerContainer());
            g.fillRectList(marks);
        }
        const auto head = area.withHeight(band);
        g.setColour(parts::to_juce(look::stop_all));
        g.fillRect(head);
        g.setColour(parts::to_juce(look::ink));
        g.drawRect(area, 1.5F);
        for (const Tick lost : one.gaps) {
            parts::paint_gap(g, {static_cast<float>(sight.x_of(static_cast<double>(lost))),
                                 area.getBottom()});
        }
        const float size = band > 20.0F ? 13.0F : 9.0F;
        // In the part that is in sight.
        const float left = std::max(area.getX(), 0.0F) + 6.0F;
        if (area.getRight() - left < size + 4.0F) {
            return;
        }
        g.setColour(parts::to_juce(look::ink));
        g.fillEllipse(left, head.getCentreY() - size / 2.0F, size, size);
        g.setFont(parts::font(band > 20.0F ? 20.0F : look::usual_text, parts::Weight::bold));
        const auto words = head.withLeft(left + size + 4.0F);
        const juce::String length = length_of(one);
        if (juce::GlyphArrangement::getStringWidth(g.getCurrentFont(), length)
            <= words.getWidth()) {
            g.drawText(length, words, juce::Justification::centredLeft, false);
        }
    }

    [[nodiscard]] juce::String gap_text(const TimelineModel::ClipView::Gap& lost) const
    {
        return "a dropout at " + text_of(lost.at, owner_.now_.song)
               + (lost.milliseconds >= 0.1 ? ", " + juce::String(lost.milliseconds, 1) + " ms"
                                          : juce::String());
    }

    // `slid` later than the clip has them now.
    void paint_contents(juce::Graphics& g, juce::Rectangle<float> area,
                        const TimelineModel::ClipView& clip, Tick slid) const
    {
        layout::Sight sight = owner_.look_.sight;
        sight.first -= static_cast<double>(slid);
        parts::paint_clip_contents(g, area, owner_.model_, clip, sight);
    }

    // What the tracks of a Group have, thin.
    void paint_member(juce::Graphics& g, const SeenRow& row, std::size_t n) const
    {
        const auto count = static_cast<float>(row.members.size());
        const float pitch = static_cast<float>(row.bounds.getHeight() - 12) / count;
        const float y = static_cast<float>(row.bounds.getY() + 6) + pitch * static_cast<float>(n);
        for (const TimelineModel::ClipView& clip : row.members[n].clips) {
            const auto own = clip.colour.value_or(row.members[n].colour);
            const auto area = bounds_of(clip, row.bounds)
                                  .withY(y)
                                  .withHeight(std::max(pitch - 3.0F, 1.0F));
            parts::paint_shape(g, area,
                               {.fill = clip.plays       ? own
                                        : clip.with_grid ? look::ground
                                                         : look::mix(look::ground, own, 0.25),
                                .outline = own, .line_width = 1.0F},
                               0.0F);
        }
    }

    TimelineView& owner_;
    std::vector<SeenRow> seen_;
    std::vector<RecordModel::Growing> growing_;
    double growing_at_ = 0.0; // when that was, in milliseconds
    std::size_t edits_ = 0;
    std::pair<std::vector<engine::ClipId>, std::optional<TimelineEditor::TimeSelection>> selected_;
    Hold hold_ = Hold::none;
    Place pressed_;
    std::optional<engine::ClipId> over_; // that the mouse is over
    CopiedClips carried_; // what is dragged, for the Grid
    std::optional<TimelineEditor::TimeSelection> time_before_; // a double-click
    std::vector<TimelineEditor::Landing> landings_; // of what comes from elsewhere
    juce::Point<Tick> to_; // of the rectangle: a tick, and down from the top of all rows
    PartKeys keys_{*this, *this, {"clip"}};
};

// The place that plays (UI-124): a line through all rows, with a triangle in the ruler. It
// moves over the rest, which stays as it is painted.
class TimelineView::PositionLine final : public juce::Component {
public:
    PositionLine() { setInterceptsMouseClicks(false, false); }
    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::live));
        juce::Path sign;
        const float middle = line_width / 2.0F;
        sign.addTriangle(0.0F, 0.0F, line_width, 0.0F, middle, 6.0F);
        g.fillPath(sign);
        g.fillRect(middle - 1.0F, 0.0F, 2.0F, static_cast<float>(getHeight()));
    }
};

// ---- The view ----------------------------------------------------------------------------

TimelineView::TimelineView(TimelineModel& model, TimelineEditor& edits, GridModel& grid, MixerModel& mixer,
                           InputModel& inputs, RecordModel& recorder, ModulationModel& modulation, LanesModel& lanes, TakesModel& takes, TempoModel& tempo, PlacesModel& places,
                           std::function<std::vector<engine::CvOutput>()> cv_outputs)
    : model_(model), edits_(edits), grid_(grid), mixer_(mixer), inputs_(inputs), recorder_(recorder), modulation_(modulation),
      lanes_model_(lanes), takes_model_(takes), places_model_(places), cv_outputs_(std::move(cv_outputs)), now_(model.now()), selections_(grid.selections()),
      ruler_(std::make_unique<Ruler>(*this)), heads_(std::make_unique<Heads>(*this)),
      clips_(std::make_unique<Clips>(*this)), line_(std::make_unique<PositionLine>()),
      row_height_(row_height_control())
{
    setOpaque(true);
    tempo_rows_ = std::make_unique<TempoRows>(
        tempo, TempoRows::Surroundings{
                   .sight = [this] { return look_.sight; },
                   .marks = [this] { return marks(); },
                   .position_text =
                       [this](Tick tick) {
                           return clip_region::format_position(tick, model_.now().song);
                       },
                   .say = [this](const std::string& refused) { say(refused); }});
    addChildComponent(*tempo_rows_);
    places_ = std::make_unique<PlaceFlags>(
        places, PlaceFlags::Surroundings{
                    .sight = [this] { return look_.sight; },
                    .position_text =
                        [this](Tick tick) {
                            return clip_region::format_position(tick, model_.now().song);
                        },
                    .snapped = [this](Tick tick) { return snapped(tick); },
                    .bar_at = [&tempo](Tick tick) { return tempo.bar_at(tick); },
                    .say = [this](const std::string& refused) { say(refused); }});
    tempo_.setTooltip("Shows how tempo and time signature change along the Timeline");
    tempo_.onClick = [this] {
        look_.tempo = !look_.tempo;
        look_changed();
        resized();
        repaint();
        show_state();
    };
    loop_.setTooltip("Plays the loop range round and round");
    loop_.onClick = [this] {
        model_.set_loops(!model_.loops());
        show_state();
    };
    follow_.setTooltip("Keeps the position in sight while playing. It waits while you look "
                       "elsewhere, until the next Play or a click here");
    follow_.onClick = [this] {
        if (!waits_) {
            look_.follow = !look_.follow;
        }
        waits_ = false;
        moved_by_hand_ = 0.0;
        look_changed();
        show_state();
    };
    all_.setTooltip("Shows the whole Timeline");
    all_.onClick = [this] { show_all(); };
    counts_.setTitle("What the ruler counts");
    counts_.setTooltip("Whether the ruler counts bars and beats, or minutes and seconds");
    counts_.setMouseClickGrabsKeyboardFocus(false);
    counts_.offer({"Bars", "Time"}, 1);
    counts_.on_choice = [this] {
        look_.in_time = counts_.getSelectedId() == 2;
        look_changed();
        time_moved();
    };
    row_height_.setTitle("Row height");
    row_height_.setTooltip("How high all rows are (double-click for as they start). Drag the "
                           "lower edge of a track's head for one");
    row_height_.setSliderStyle(juce::Slider::LinearHorizontal);
    row_height_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    row_height_.onValueChange = [this] {
        set_taller(std::nullopt, static_cast<int>(std::lround(row_height_.getValue())));
    };
    draw_.setClickingTogglesState(true);
    draw_.setTooltip("Dragging in a lane draws: a value for each step that Snap has, or with Alt "
                     "held a line that follows the hand");
    use_.setClickingTogglesState(true);
    use_.setTitle("Use by dragging");
    use_.setTooltip("Dragging over a part of a take uses it at once");
    step_.setTitle("Snap");
    step_.setTooltip("What clips and the loop range snap to when they are dragged: lines this "
                     "far apart, or those in sight. Alt held does not snap");
    step_.setMouseClickGrabsKeyboardFocus(false);
    juce::StringArray steps{"By zoom"};
    for (const auto& [ticks, name] : edits_.steps()) {
        steps.add(utf8(name));
    }
    step_.offer(steps, 1);
    step_.on_choice = [this] {
        const int chosen = step_.getSelectedId();
        look_.step = chosen > 1 ? std::optional(static_cast<std::size_t>(chosen - 2)) : std::nullopt;
        edits_.set_step(look_.step);
        look_changed();
    };
    time_bar_.setTitle("Time");
    rows_bar_.setTitle("Rows");
    pinned_bar_.setTitle("Lanes of Main and Returns");
    for (juce::ScrollBar* const bar : {&time_bar_, &rows_bar_, &pinned_bar_}) {
        bar->setAutoHide(false);
        bar->addListener(this);
        addAndMakeVisible(*bar);
    }
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &tempo_, &loop_, &follow_, &all_, &counts_, ruler_.get(), places_.get(), &heads_clip_, clips_.get(),
             &row_height_, &step_, &draw_, &use_}) {
        addAndMakeVisible(part);
    }
    heads_clip_.addAndMakeVisible(*heads_);
    addAndMakeVisible(pinned_heads_clip_);
    addAndMakeVisible(pinned_curves_clip_);
    pinned_heads_clip_.addAndMakeVisible(pinned_heads_);
    pinned_curves_clip_.addAndMakeVisible(pinned_curves_);
    lanes_ = std::make_unique<LaneRows>(lanes_model_, lane_surroundings());
    takes_ = std::make_unique<TakeRows>(takes_model_, take_surroundings());
    addChildComponent(*line_);
    sync_rows();
    startTimerHz(refreshes_per_second);
}

TimelineView::~TimelineView()
{
    stopTimer();
}

int TimelineView::ruler_y() const
{
    return look_.tempo && !large() ? TempoRows::height : 0;
}

double TimelineView::time_width() const
{
    return clips_->getWidth();
}

std::vector<layout::Mark> TimelineView::marks() const
{
    return look_.in_time ? layout::time_marks(look_.sight, time_width(), now_.song)
                         : layout::song_marks(look_.sight, time_width(), now_.song);
}

Tick TimelineView::snapped(Tick tick) const
{
    return edits_.to_line(tick, look_.sight);
}

Tick TimelineView::tick_at_x(int x) const
{
    return static_cast<Tick>(std::llround(look_.sight.tick_at(x)));
}

bool TimelineView::on_clips() const
{
    return clips_->hasKeyboardFocus(false);
}

void TimelineView::say(const std::string& refused) const
{
    if (on_message) {
        on_message(refused);
    }
}

void TimelineView::show_layout(WindowLayout wanted)
{
    const auto& sizes =
        wanted == WindowLayout::perform ? layout::perform_sizes : layout::build_sizes;
    if (sizes != sizes_) {
        sizes_ = sizes;
        heads_->show_state();
        resized();
        repaint();
    }
}

void TimelineView::set_look(const TimelineLook& look)
{
    look_ = look;
    waits_ = false;
    counts_.follow(look_.in_time ? 2 : 1);
    step_.follow(look_.step ? static_cast<int>(*look_.step) + 2 : 1);
    edits_.set_step(look_.step);
    lanes_model_.open_again(look_.lanes, look_.unfolded);
    takes_model_.open_again(look_.takes);
    resized();
    repaint();
    show_state();
}

void TimelineView::look_changed() const
{
    if (on_look_changed) {
        on_look_changed();
    }
}

void TimelineView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    g.setColour(parts::to_juce(look::panel));
    g.fillRect(0, ruler_y(), sizes_.head_width, sizes_.rows_y() - 2);
    g.setColour(parts::to_juce(look::muted));
    g.setFont(parts::font(look::smallest_text));
    g.drawText("Row height", 10, getHeight() - bar_room, 62, bar_room,
               juce::Justification::centredLeft, false);
    g.drawText("Snap", 122, getHeight() - bar_room, 30, bar_room,
               juce::Justification::centredLeft, false);
}

void TimelineView::resized()
{
    const int time_x = sizes_.head_width + gap;
    const int wide = std::max(0, getWidth() - time_x - bar_room);
    const int top = ruler_y() + sizes_.rows_y();
    const int bottom = std::max(top, getHeight() - bar_room);
    tempo_rows_->setVisible(ruler_y() > 0);
    tempo_rows_->setBounds(0, 0, time_x + wide, TempoRows::height);
    tempo_rows_->place(sizes_.head_width, time_x);
    ruler_->setBounds(time_x, ruler_y(), wide, sizes_.rows_y());
    places_->setBounds(time_x, ruler_y() + sizes_.loop_height, wide, sizes_.ruler_height);
    // Those without a row have as much as they need, up to half of it all; then they scroll.
    const int all_pinned = large() ? 0 : lanes_->room_without_row();
    const int pinned = std::min(all_pinned, (bottom - top) / 2);
    const int rows_end = bottom - pinned;
    const int bar_x = time_x + wide + (bar_room - bar_width) / 2;
    heads_clip_.setBounds(0, top, sizes_.head_width, rows_end - top);
    clips_->setBounds(time_x, top, wide, rows_end - top);
    rows_bar_.setBounds(bar_x, top, bar_width, rows_end - top);
    pinned_heads_clip_.setBounds(0, rows_end, sizes_.head_width, pinned);
    pinned_curves_clip_.setBounds(time_x, rows_end, wide, pinned);
    pinned_bar_.setBounds(bar_x, rows_end, bar_width, pinned);
    pinned_heads_.setSize(sizes_.head_width, all_pinned);
    pinned_curves_.setSize(wide, all_pinned);
    pinned_bar_.setRangeLimits(0.0, std::max(all_pinned, 1), juce::dontSendNotification);
    pinned_bar_.setVisible(all_pinned > pinned);
    set_pinned_scroll(pinned_y_);
    time_bar_.setBounds(time_x, bottom + (bar_room - bar_width) / 2, wide, bar_width);
    row_height_.setBounds(70, bottom, 50, bar_room);
    step_.setBounds(152, bottom + 1, 80, bar_room - 2);
    draw_.setBounds(236, bottom + 1, 42, bar_room - 2);
    use_.setBounds(280, bottom + 1, 36, bar_room - 2);
    draw_.setVisible(!large()); // Perform has no lanes

    auto switches = juce::Rectangle<int>(6, ruler_y() + 11, sizes_.head_width - 12, 24);
    tempo_.setVisible(!large());
    for (const auto& [button, width] :
         {std::pair{&tempo_, 52}, {&loop_, 44}, {&follow_, 52}, {&all_, 62}}) {
        if (button->isVisible()) {
            button->setBounds(switches.removeFromLeft(width));
            switches.removeFromLeft(5);
        }
    }
    counts_.setBounds(switches.removeFromLeft(76));
    place_rows();
    time_moved();
}

void TimelineView::sync_rows()
{
    std::vector<Row> rows;
    for (const std::size_t track : model_.rows()) {
        Row row;
        row.track = grid_.track_id(track);
        row.position = track;
        row.name = utf8(grid_.track_name(track));
        row.colour = grid_.track_colour(track).value_or(look::muted);
        row.selected = grid_.is_track_selected(track);
        row.group = grid_.is_group(track);
        row.folded = row.group && grid_.is_folded(track);
        const auto groups = grid_.groups_over(track);
        row.depth = groups.size() - (row.group ? 1U : 0U);
        for (std::size_t n = track + 1; row.group && n < grid_.track_count(); ++n) {
            const auto over = grid_.groups_over(n);
            if (std::ranges::find(over, track) == over.end()) {
                break; // a Group is right before all that it holds
            }
            if (!grid_.is_group(n)) {
                row.holds.push_back(n);
            }
        }
        rows.push_back(std::move(row));
    }
    if (rows == rows_) {
        return;
    }
    const bool same_tracks = std::ranges::equal(rows, rows_, {}, &Row::track, &Row::track);
    rows_ = std::move(rows);
    if (!same_tracks) {
        heads_->sync();
        place_rows();
        heads_->show_state();
    }
    heads_->repaint();
    clips_->repaint();
}

void TimelineView::place_rows()
{
    if (!large() && lanes_->room_without_row() != pinned_heads_.getHeight()) {
        resized(); // which comes back here
        return;
    }
    std::vector<int> heights;
    std::vector<int> under;
    for (const Row& row : rows_) {
        under.push_back(large() ? 0
                                : takes_->room_under(row.track) + lanes_->room_under(row.track));
        heights.push_back(std::min(sizes_.row_height + look_.taller_of(static_cast<std::uint64_t>(row.track)),
                                   layout::most_row_height));
    }
    heights_ = layout::Rows(std::move(heights), under);
    heads_->setSize(sizes_.head_width, std::max(heights_.content_height(), 1));
    heads_->place();
    heads_->repaint();
    clips_->repaint();
    set_scroll(scroll_y_);
    place_lanes();
    if (editor_) {
        finish_rename(false);
    }
}

void TimelineView::set_scroll(int y)
{
    const int seen = clips_->getHeight();
    const int all = heights_.content_height();
    scroll_y_ = std::clamp(y, 0, std::max(0, all - seen));
    heads_->setTopLeftPosition(0, -scroll_y_);
    rows_bar_.setRangeLimits(0.0, std::max(all, seen), juce::dontSendNotification);
    rows_bar_.setCurrentRange(scroll_y_, seen, juce::dontSendNotification);
    rows_bar_.setVisible(all > seen);
    clips_->repaint();
    place_lanes();
}

void TimelineView::set_pinned_scroll(int y)
{
    const int seen = pinned_heads_clip_.getHeight();
    pinned_y_ = std::clamp(y, 0, std::max(0, pinned_heads_.getHeight() - seen));
    pinned_heads_.setTopLeftPosition(0, -pinned_y_);
    pinned_curves_.setTopLeftPosition(0, -pinned_y_);
    pinned_bar_.setCurrentRange(pinned_y_, seen, juce::dontSendNotification);
}

// ---- The Lanes ---------------------------------------------------------------------------

LaneRows::Surroundings TimelineView::lane_surroundings()
{
    const auto position_of = [this](engine::TrackId track) { return grid_.track_position(track); };
    return {.time = {.sight = [this] { return look_.sight; },
                     .marks = [this] { return marks(); },
                     .snapped = [this](Tick tick) { return edits_.snapped(tick, look_.sight); },
                     .step = [this] { return edits_.step(look_.sight); },
                     .position_text =
                         [this](Tick tick) {
                             return clip_region::format_position(tick, now_.song);
                         },
                     .position_of =
                         [this](const std::string& text) {
                             return clip_region::parse_position(text, now_.song);
                         },
                     .value_text = {},
                     .value_of = {},
                     .keep = {},
                     .go_along =
                         [this](int by) { set_sight(layout::scrolled(look_.sight, by), true); },
                     .draws = [this] { return draw_.getToggleState(); },
                     .position = [this] { return now_.position; },
                     .copy = {},
                     .copied = {},
                     .say = {}},
            .say = [this](const std::string& refused) { say(refused); },
            .name_of =
                [this, position_of](engine::TrackId track) {
                    const auto at = position_of(track);
                    return at ? utf8(grid_.track_name(*at)) : juce::String("Main");
                },
            .colour_of =
                [this, position_of](engine::TrackId track) {
                    const auto at = position_of(track);
                    return parts::to_juce(at ? grid_.track_colour(*at).value_or(look::muted)
                                             : look::muted);
                },
            .changed = [this] { place_rows(); }};
}

void TimelineView::place_lanes()
{
    std::vector<LaneRows::Place> places;
    std::vector<TakeRows::Place> takes;
    if (!large()) {
        for (std::size_t n = 0; n < rows_.size() && n < heights_.count(); ++n) {
            const int y = heights_.y(n) + heights_.height(n) + layout::row_gap;
            takes.push_back({.track = rows_[n].track, .heads_y = y, .strips_y = y - scroll_y_});
            const int lanes_y = y + takes_->room_under(rows_[n].track);
            places.push_back({.track = rows_[n].track, .heads_y = lanes_y,
                              .curves_y = lanes_y - scroll_y_});
        }
        places.push_back({});
    }
    takes_->place(takes, *heads_, *clips_);
    lanes_->place(places, *heads_, *clips_, pinned_heads_, pinned_curves_);
    use_.setVisible(!large() && std::ranges::any_of(rows_, [this](const Row& row) {
        return takes_model_.open(row.track);
    }));
    auto open = lanes_model_.remembered();
    auto unfolded = lanes_model_.remembered_unfolded();
    auto open_takes = takes_model_.remembered();
    if (open != look_.lanes || unfolded != look_.unfolded || open_takes != look_.takes) {
        look_.takes = std::move(open_takes);
        look_.lanes = std::move(open);
        look_.unfolded = std::move(unfolded);
        look_changed();
    }
}

void TimelineView::reveal_lane(const engine::ModulationDestination& destination)
{
    sync_rows();
    place_rows();
    auto* const head = lanes_->head_of(destination);
    if (head == nullptr) {
        return;
    }
    const auto show = [head](int from, int seen) {
        return std::clamp(from, head->getBottom() - seen, std::max(head->getY(), 0));
    };
    if (head->getParentComponent() == &pinned_heads_) {
        set_pinned_scroll(show(pinned_y_, pinned_heads_clip_.getHeight()));
    } else {
        set_scroll(show(scroll_y_, clips_->getHeight()));
    }
    lanes_->focus_on(destination);
}

void TimelineView::switch_lanes()
{
    sync_rows(); // the selection may have changed just now
    for (const Row& row : rows_) {
        if (row.selected) {
            lanes_model_.switch_track(row.track);
        }
    }
    place_rows();
}

void TimelineView::switch_takes()
{
    if (large()) {
        say("Take rows are closed in Perform.");
        return;
    }
    sync_rows(); // the selection may have changed just now
    std::vector<engine::TrackId> tracks;
    for (const Row& row : rows_) {
        if (row.selected) {
            tracks.push_back(row.track);
        }
    }
    if (std::ranges::none_of(tracks, [this](engine::TrackId track) {
            return takes_model_.rows(track) > 0;
        })) {
        say("The selected tracks have no takes.");
        return;
    }
    takes_model_.switch_tracks(tracks);
    place_rows();
}

bool TimelineView::on_takes() const
{
    return takes_->has_focus();
}

TakeRows::Surroundings TimelineView::take_surroundings()
{
    return {.timeline = model_,
            .sight = [this] { return look_.sight; },
            .marks = [this] { return marks(); },
            .snapped = [this](Tick tick) { return edits_.snapped(tick, look_.sight); },
            .step = [this] { return edits_.step(look_.sight); },
            .position = [this] { return now_.position; },
            .position_text = [this](Tick tick) { return text_of(tick, now_.song); },
            .go_along = [this](int by) { set_sight(layout::scrolled(look_.sight, by), true); },
            .show =
                [this](Tick tick) {
                    const double x = look_.sight.x_of(static_cast<double>(tick));
                    if (x < 0.0 || x > time_width()) {
                        set_sight(layout::following(look_.sight, tick, time_width()), true);
                    }
                },
            .uses = [this] { return use_.isVisible() && use_.getToggleState(); },
            .say = [this](const std::string& refused) { say(refused); },
            .name_of =
                [this](engine::TrackId track) {
                    const auto at = grid_.track_position(track);
                    return at ? utf8(grid_.track_name(*at)) : juce::String();
                },
            .colour_of =
                [this](engine::TrackId track) {
                    const auto at = grid_.track_position(track);
                    return parts::to_juce(at ? grid_.track_colour(*at).value_or(look::muted)
                                             : look::muted);
                },
            .taller = [this] { return look_.takes_taller; },
            .set_taller =
                [this](int taller) {
                    look_.takes_taller = taller;
                    place_rows();
                    look_changed();
                },
            .copy =
                [this] {
                    if (on_copy) {
                        on_copy();
                    }
                }};
}

void TimelineView::reveal(std::size_t track)
{
    sync_rows();
    const auto row = std::ranges::find(rows_, track, &Row::position);
    if (row == rows_.end()) {
        return;
    }
    const auto n = static_cast<std::size_t>(row - rows_.begin());
    const int top = heights_.y(n);
    const int bottom = top + heights_.height(n);
    if (top < scroll_y_) {
        set_scroll(top);
    } else if (bottom > scroll_y_ + clips_->getHeight()) {
        set_scroll(bottom - clips_->getHeight());
    }
}

void TimelineView::go_to(engine::ClipId clip)
{
    for (const Row& row : rows_) {
        for (const TimelineModel::ClipView& each : model_.clips(row.position, 0, last_tick() + 1)) {
            if (each.id == clip) {
                edits_.select(clip);
                reveal(row.position);
                set_sight(layout::following(look_.sight, each.start, time_width()), true);
                clips_->grabKeyboardFocus();
                clips_->keys_to(clip);
                return;
            }
        }
    }
}

void TimelineView::go_to_place(engine::PlaceId place)
{
    for (const PlacesModel::View& each : places_model_.places()) {
        if (each.id == place) {
            set_sight(layout::following(look_.sight, each.at, time_width()), true);
            places_->go_to(place);
        }
    }
}

void TimelineView::go_to_take(engine::TrackId track, engine::ClipId take, Tick position)
{
    const auto row = std::ranges::find(rows_, track, &Row::track);
    if (row == rows_.end()) {
        return;
    }
    if (!takes_model_.open(track)) {
        takes_model_.switch_track(track);
        place_rows();
    }
    takes_model_.select(take);
    reveal(row->position);
    set_sight(layout::following(look_.sight, position, time_width()), true);
    if (large()) {
        say("Take rows are closed in Perform.");
        return;
    }
    if (const auto& selected = takes_model_.selected()) {
        takes_->focus_on(track, selected->row);
    }
}

std::optional<std::pair<std::size_t, std::size_t>> TimelineView::in_sight() const
{
    const auto first = heights_.at(scroll_y_);
    const auto last = heights_.at(
        std::min(scroll_y_ + clips_->getHeight(), heights_.content_height()) - 1);
    if (!first || !last || *last >= rows_.size() || (*first == 0 && *last + 1 == rows_.size())) {
        return std::nullopt;
    }
    const auto& end = rows_[*last];
    // What is folded away counts with its Group.
    return std::pair{rows_[*first].position,
                     end.folded && !end.holds.empty() ? end.holds.back() : end.position};
}

void TimelineView::set_taller(std::optional<engine::TrackId> track, int taller)
{
    taller = std::clamp(taller, 0, static_cast<int>(most_taller));
    if (track) {
        look_.own_taller[static_cast<std::uint64_t>(*track)] = taller;
    } else {
        look_.taller = taller;
        look_.own_taller.clear();
    }
    place_rows();
    look_changed();
}

// ---- The time ----------------------------------------------------------------------------

Tick TimelineView::last_tick() const
{
    return std::max({model_.end(), model_.loop_range().end, now_.position});
}

void TimelineView::set_sight(const layout::Sight& sight, bool by_hand)
{
    layout::Sight held = sight;
    held.first = std::clamp(held.first, 0.0, static_cast<double>(last_tick()));
    if (held == look_.sight) {
        return;
    }
    look_.sight = held;
    if (by_hand && now_.playing) {
        moved_by_hand_ = juce::Time::getMillisecondCounterHiRes();
        const double x = held.x_of(static_cast<double>(now_.position));
        waits_ = x < 0.0 || x >= time_width();
        show_state();
    }
    time_moved();
    look_changed();
}

void TimelineView::time_moved()
{
    place_time_bar();
    place_line();
    ruler_->repaint();
    places_->repaint();
    tempo_rows_->repaint_times();
    clips_->repaint();
    lanes_->repaint_curves();
    takes_->repaint_strips();
}

void TimelineView::place_time_bar()
{
    const double seen = look_.sight.ticks_in(time_width());
    time_bar_.setRangeLimits(0.0, static_cast<double>(last_tick()) + seen,
                             juce::dontSendNotification);
    time_bar_.setCurrentRange(look_.sight.first, seen, juce::dontSendNotification);
}

void TimelineView::place_line()
{
    const double x = look_.sight.x_of(static_cast<double>(now_.position));
    const bool shown = x >= 0.0 && x < time_width();
    line_->setVisible(shown);
    if (shown) {
        const int top = ruler_y() + sizes_.rows_y() - 6;
        line_->setBounds(clips_->getX() + static_cast<int>(std::lround(x)) - line_width / 2, top,
                         line_width, pinned_curves_clip_.getBottom() - top);
    }
}

void TimelineView::show_all()
{
    const Tick least = 4 * now_.signature.ticks_per_bar();
    set_sight(layout::showing(0, std::max(model_.end(), least), time_width()), true);
}

void TimelineView::show_selection()
{
    if (const auto range = edits_.selected_range()) {
        set_sight(layout::showing(range->start, range->end, time_width()), true);
    }
}

void TimelineView::zoom(double factor)
{
    // Around the position, if that is in sight.
    const double x = look_.sight.x_of(static_cast<double>(now_.position));
    set_sight(layout::zoomed(look_.sight, factor,
                             x >= 0.0 && x < time_width() ? x : time_width() / 2.0),
              true);
}

void TimelineView::follow()
{
    if (look_.follow && !waits_ && now_.playing && !clips_->held()) {
        const layout::Sight next = layout::following(look_.sight, now_.position, time_width());
        if (next != look_.sight
            && juce::Time::getMillisecondCounterHiRes() - moved_by_hand_ < looking_ms) {
            // The position ran out of sight between two turns of the wheel.
            waits_ = true;
            show_state();
            return;
        }
        set_sight(next, false);
    }
}

void TimelineView::mouseWheelMove(const juce::MouseEvent& event,
                                  const juce::MouseWheelDetails& wheel)
{
    const auto at = event.getEventRelativeTo(clips_.get()).position;
    const float turned = wheel.deltaY != 0.0F ? wheel.deltaY : wheel.deltaX;
    if (event.mods.isCommandDown()) {
        set_sight(layout::zoomed(look_.sight, std::pow(zoom_per_wheel_unit, static_cast<double>(turned) * 2.0),
                                 std::clamp(static_cast<double>(at.x), 0.0, time_width())),
                  true);
    } else if (event.mods.isShiftDown() || std::abs(wheel.deltaX) > std::abs(wheel.deltaY)) {
        const float along = wheel.deltaX != 0.0F ? wheel.deltaX : wheel.deltaY;
        set_sight(layout::scrolled(look_.sight, static_cast<double>(-along * pixels_per_wheel_unit)), true);
    } else if (pinned_heads_clip_.contains(event.getEventRelativeTo(&pinned_heads_clip_).getPosition())
               || pinned_curves_clip_.contains(
                   event.getEventRelativeTo(&pinned_curves_clip_).getPosition())) {
        set_pinned_scroll(pinned_y_
                          - static_cast<int>(std::lround(wheel.deltaY * pixels_per_wheel_unit)));
    } else {
        set_scroll(scroll_y_
                   - static_cast<int>(std::lround(wheel.deltaY * pixels_per_wheel_unit)));
    }
}

void TimelineView::scrollBarMoved(juce::ScrollBar* bar, double new_start)
{
    if (bar == &rows_bar_) {
        set_scroll(static_cast<int>(std::lround(new_start)));
    } else if (bar == &pinned_bar_) {
        set_pinned_scroll(static_cast<int>(std::lround(new_start)));
    } else {
        set_sight({.first = new_start, .zoom = look_.sight.zoom}, true);
    }
}

// ---- From elsewhere -----------------------------------------------------------------------

void TimelineView::carry(Carry what, juce::Point<int> screen, const CopiedClips& clips, bool free)
{
    const auto drop = what == Carry::leave
                          ? std::nullopt
                          : clips_->drop_at(clips_->getLocalPoint(nullptr, screen), free);
    clips_->show_landings(what == Carry::over && drop
                              ? edits_.landings(clips, drop->track, drop->at)
                              : std::vector<TimelineEditor::Landing>{});
    if (what == Carry::drop && drop) {
        say(edits_.put(clips, drop->track, drop->at));
    }
}

bool TimelineView::isInterestedInFileDrag(const juce::StringArray&)
{
    return true;
}

void TimelineView::fileDragMove(const juce::StringArray&, int x, int y)
{
    const auto drop = clips_->drop_at(clips_->getLocalPoint(this, juce::Point<int>(x, y)), false);
    // How long it will be is not known yet: a bar.
    clips_->show_landings(
        drop ? std::vector{TimelineEditor::Landing{drop->track, drop->at,
                                                   drop->at + now_.signature.ticks_per_bar(), {}}}
             : std::vector<TimelineEditor::Landing>{});
}

void TimelineView::fileDragExit(const juce::StringArray&)
{
    clips_->show_landings({});
}

void TimelineView::filesDropped(const juce::StringArray& files, int x, int y)
{
    clips_->show_landings({});
    const auto drop = clips_->drop_at(clips_->getLocalPoint(this, juce::Point<int>(x, y)), false);
    if (!drop) {
        say(rows_.empty() ? "Add a track first." : "Drop files on a row.");
        return;
    }
    std::vector<std::filesystem::path> paths;
    for (const juce::String& file : files) {
        paths.push_back(path_of(juce::File(file)));
    }
    say(edits_.import(paths, drop->track, drop->at));
    // As after a click: Delete and the like are for the new clips, not for their track.
    clips_->grabKeyboardFocus();
    clips_->repaint();
}

std::optional<BrowserModel::Place> TimelineView::place_at(juce::Point<int> screen) const
{
    if (!getLocalBounds().contains(getLocalPoint(nullptr, screen))) {
        return std::nullopt;
    }
    auto at = clips_->getLocalPoint(nullptr, screen);
    at.x = std::max(at.x, 0);
    const auto drop = clips_->drop_at(at, false);
    const auto track = drop ? grid_.track_position(drop->track) : std::nullopt;
    if (!track) {
        return BrowserModel::Place{};
    }
    return BrowserModel::Place{.kind = BrowserModel::Place::Kind::timeline,
                               .track = *track,
                               .at = drop->at};
}

// ---- What is selected, and names ---------------------------------------------------------

void TimelineView::select(engine::TrackId id, juce::ModifierKeys with)
{
    if (on_message) {
        on_message({}); // what the last action said is old now
    }
    const auto track = grid_.track_position(id);
    if (!track) {
        return;
    }
    // Those of the Timeline stay selected with it, where the caller does not let go of them.
    auto clips = grid_.timeline_clips();
    if (with.isPopupMenu()) {
        grid_.pick_track(*track);
    } else if (with.isCommandDown()) {
        grid_.toggle_track(*track);
    } else if (with.isShiftDown()) {
        grid_.select_tracks_to(*track);
    } else {
        grid_.select_track(*track);
    }
    grid_.timeline_clips() = std::move(clips);
    sync_rows();
    if (with.isPopupMenu() && on_track_menu) {
        on_track_menu();
    }
}

void TimelineView::rename(engine::TrackId track)
{
    finish_rename(false);
    const auto at = grid_.track_position(track);
    if (!at || grid_.held_back()) {
        return;
    }
    reveal(*at);
    const auto row = std::ranges::find(rows_, track, &Row::track);
    if (row == rows_.end()) {
        return;
    }
    renaming_ = track;
    editor_ = std::make_unique<juce::TextEditor>();
    editor_->setTitle("Name");
    editor_->setText(row->name, false);
    editor_->selectAll();
    editor_->onReturnKey = [this] { finish_rename(true); };
    editor_->onEscapeKey = [this] { finish_rename(false); };
    editor_->onFocusLost = [this] { finish_rename(true); };
    heads_->addAndMakeVisible(*editor_);
    editor_->setBounds(heads_->name_bounds(static_cast<std::size_t>(row - rows_.begin())));
    editor_->grabKeyboardFocus();
}

void TimelineView::finish_rename(bool apply)
{
    if (!editor_) {
        return;
    }
    // Taken out first: this is called from the editor's own callbacks.
    auto editor = std::shared_ptr<juce::TextEditor>(std::move(editor_));
    const std::string name = editor->getText().toStdString();
    heads_->removeChildComponent(editor.get());
    juce::MessageManager::callAsync([editor] {}); // destroyed after the callback returns
    if (const auto track = grid_.track_position(renaming_); apply && track && !name.empty()) {
        grid_.rename_track(*track, name);
        sync_rows();
    }
}

// ---- The refresh -------------------------------------------------------------------------

void TimelineView::show_state()
{
    tempo_.setToggleState(look_.tempo, juce::dontSendNotification);
    loop_.setToggleState(model_.loops(), juce::dontSendNotification);
    follow_.setToggleState(look_.follow && !waits_, juce::dontSendNotification);
    row_height_.follow(look_.taller);
}

void TimelineView::timerCallback()
{
    const TimelineModel::Now before = std::exchange(now_, model_.now());
    if (!isShowing()) {
        return;
    }
    sync_rows();
    if (grid_.selections() != selections_) {
        selections_ = grid_.selections();
        if (const auto selected = grid_.selection();
            selected.kind == GridModel::Selection::Kind::track) {
            reveal(selected.track);
        }
    }
    if (now_.playing && !before.playing) {
        waits_ = false;
        moved_by_hand_ = 0.0;
    }
    follow();
    if (!(now_.song == before.song)) {
        time_moved();
    } else if (now_.position != before.position) {
        place_line();
    }
    if (const auto loop = std::tuple{model_.loop_range(), model_.loops(), model_.punches()};
        loop != seen_loop_) {
        seen_loop_ = loop;
        ruler_->repaint();
    }
    place_time_bar();
    show_state();
    tempo_rows_->show_state();
    places_->show_state();
    heads_->show_state();
    clips_->repaint_changed();
    const bool other_takes = takes_->show_state();
    if (lanes_->show_state() || other_takes) {
        place_rows(); // undone, or a parameter has gone
    }
}

} // namespace evenflow::app
