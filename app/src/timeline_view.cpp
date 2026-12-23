// SPDX-License-Identifier: AGPL-3.0-or-later

#include "timeline_view.hpp"

#include "back_button.hpp"
#include "parts.hpp"
#include "timeline_painter.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/app/status_text.hpp>

#include <algorithm>
#include <cmath>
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

juce::String text_of(Tick tick, const engine::TimeSignature& signature)
{
    return position_text(tick, engine::Meter{.signature = signature});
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
        const auto range = loop_bounds();
        parts::paint_shape(g, range.toFloat(),
                           on ? look::PartStyle{.fill = look::ink}
                              : look::PartStyle{.fill = look::bar, .outline = look::edge,
                                                .line_width = 1.0F},
                           2.0F);
        g.setColour(parts::to_juce(look::edge));
        g.fillRect(range.withWidth(5));
        g.fillRect(range.withLeft(range.getRight() - 5));
        const juce::String words = on ? "Loop" : "Loop off";
        const auto seen = range.getIntersection(getLocalBounds());
        if (seen.getWidth() > 70) {
            g.setColour(parts::to_juce(on ? look::ink_on_light : look::muted));
            g.setFont(parts::font(look::smallest_text, parts::Weight::semi_bold));
            g.drawText(words, seen, juce::Justification::centred, false);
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
        const auto signature = owner_.now_.signature;
        const engine::LoopRange loop = owner_.model_.loop_range();
        const auto range = loop_bounds();
        std::vector<PaintedPart> parts{
            {.role = "ruler", .name = "Position",
             .value = text_of(owner_.now_.position, signature),
             .bounds = getLocalBounds().withTrimmedTop(owner_.sizes_.loop_height)},
            {.role = "loop", .name = "Loop range",
             .value = text_of(loop.start, signature) + " to " + text_of(loop.end, signature),
             .bounds = range, .on = owner_.model_.loops()},
            {.role = "loop start", .name = "Start of the loop",
             .value = text_of(loop.start, signature), .bounds = range.withWidth(5)},
            {.role = "loop end", .name = "End of the loop",
             .value = text_of(loop.end, signature),
             .bounds = range.withLeft(range.getRight() - 5)}};
        for (const layout::Mark& mark : owner_.marks()) {
            if (!mark.label.empty()) {
                parts.push_back({.role = "mark", .name = juce::String(mark.label), .value = {},
                                 .bounds = {static_cast<int>(mark.x), owner_.sizes_.loop_height,
                                            1, owner_.sizes_.ruler_height}});
            }
        }
        return parts;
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
        case Hold::position: {
            // To a line first, from a place between two.
            const Tick now = owner_.now_.position;
            const Tick line = now / step * step;
            owner_.model_.locate(by < 0 && line != now ? line : line + by);
            return;
        }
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
                            {owner_.mixer_, owner_.modulation_,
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
        }
        all_ = std::move(heads);
    }

    void show_state()
    {
        const bool mapping = owner_.modulation_.mapping();
        const auto outputs = owner_.cv_outputs_();
        bool tagged = false;
        for (std::size_t n = 0; n < all_.size() && n < owner_.rows_.size(); ++n) {
            Head& head = *all_[n];
            const auto at = owner_.mixer_.track_position(head.track);
            if (!at) {
                continue; // deleted since the last refresh
            }
            head.level.name(owner_.rows_[n].name);
            auto side = owner_.grid_.side(*at);
            head.back.show(owner_.rows_[n].name, side, owner_.large());
            if (side != head.side) {
                head.side = std::move(side);
                repaint(bounds_of(n));
            }
            tagged |= head.level.show(owner_.mixer_.strip(*at), owner_.mixer_.track_meter(*at),
                                      mapping);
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
            level.place_buttons(mute, solo);
            all_[n]->back.setBounds(solo.getRight() + 6, solo.getY(),
                                    getWidth() - solo.getRight() - 10, tall);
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
        return row && at.y >= bounds_of(*row).getBottom() - edge_reach / 2 ? row : std::nullopt;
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
        auto area = name_bounds(n).translated(0, name_bounds(n).getHeight()).withTrimmedLeft(8);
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
        const std::size_t edits = owner_.model_.edits();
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
            for (const TimelineModel::ClipView& clip : row.clips) {
                const auto area = bounds_of(clip, row.bounds.reduced(0, 2));
                if (area.expanded(3, 0).intersects(g.getClipBounds().toFloat())) {
                    paint_clip(g, area, clip, row.colour);
                }
            }
            for (std::size_t n = 0; n < row.members.size(); ++n) {
                paint_member(g, row, n);
            }
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        for (const SeenRow& row : in_sight()) {
            for (const TimelineModel::ClipView& clip : row.clips) {
                juce::StringArray says{clip.midi ? "notes" : "audio"};
                if (!clip.active) {
                    says.add("off");
                }
                if (clip.offline) {
                    says.add("missing");
                }
                if (clip.with_grid) {
                    says.add("waits, as its track is with the Grid");
                }
                says.add("at " + text_of(clip.start, owner_.now_.signature));
                parts.push_back({.role = "clip", .name = utf8(clip.name),
                                 .value = says.joinIntoString(", "),
                                 .bounds = bounds_of(clip, row.bounds.reduced(0, 2))
                                               .getSmallestIntegerContainer()
                                               .getIntersection(getLocalBounds()),
                                 .colour = parts::to_juce(clip.colour.value_or(row.colour)),
                                 .on = clip.plays});
            }
        }
        return parts;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        grabKeyboardFocus();
        const auto row = owner_.heights_.at(event.y + owner_.scroll_y_);
        if (row && *row < owner_.rows_.size()) {
            owner_.select(owner_.rows_[*row].track, event.mods);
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

private:
    struct SeenRow {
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

    [[nodiscard]] bool still_read(const SeenRow& row) const
    {
        return std::ranges::any_of(row.clips, [this](const TimelineModel::ClipView& clip) {
            return !clip.midi && !clip.offline && !owner_.model_.sound_complete(clip.id);
        });
    }

    [[nodiscard]] juce::Rectangle<float> bounds_of(const TimelineModel::ClipView& clip,
                                                   juce::Rectangle<int> row) const
    {
        const auto& sight = owner_.look_.sight;
        const double left = std::max(sight.x_of(static_cast<double>(clip.start)), -1.0e6);
        const double right = std::min(sight.x_of(static_cast<double>(clip.end)), 1.0e6);
        const double wide = std::max<double>(right - left - 1.0, layout::least_clip_width);
        return {static_cast<float>(left), static_cast<float>(row.getY()),
                static_cast<float>(wide), static_cast<float>(row.getHeight())};
    }

    void paint_clip(juce::Graphics& g, juce::Rectangle<float> area,
                    const TimelineModel::ClipView& clip, engine::Colour colour) const
    {
        parts::TimelineClipPicture picture{.clip = clip, .colour = clip.colour.value_or(colour),
                                           .large = owner_.large()};
        const auto& sight = owner_.look_.sight;
        double last = -1.0e9;
        for (const Tick round : clip.comes_round) {
            // Closer than this they would be a bar.
            if (const double x = sight.x_of(static_cast<double>(round)); x - last >= 10.0) {
                picture.rounds.push_back(static_cast<float>(x));
                last = x;
            }
        }
        parts::paint_timeline_clip(
            g, area, getLocalBounds().toFloat(), picture,
            [&](juce::Rectangle<float> inside) { paint_contents(g, inside, clip); });
    }

    void paint_contents(juce::Graphics& g, juce::Rectangle<float> area,
                        const TimelineModel::ClipView& clip) const
    {
        const auto& sight = owner_.look_.sight;
        const auto shown =
            g.getClipBounds().getIntersection(area.getSmallestIntegerContainer());
        if (shown.isEmpty()) {
            return;
        }
        juce::RectangleList<float> marks;
        const double from = sight.tick_at(shown.getX());
        const double to = sight.tick_at(shown.getRight());
        if (clip.midi) {
            const float thick = std::min(3.0F, area.getHeight() / 6.0F);
            for (const auto& note : owner_.model_.notes(clip.id, static_cast<Tick>(from),
                                                        static_cast<Tick>(to) + 1)) {
                const auto x = static_cast<float>(sight.x_of(static_cast<double>(note.start)));
                const auto end = static_cast<float>(sight.x_of(static_cast<double>(note.end)));
                marks.addWithoutMerging(
                    {x + 1.0F,
                     area.getY() + static_cast<float>(1.0 - note.pitch) * (area.getHeight() - thick),
                     std::max(end - x - 1.0F, 1.0F), thick});
            }
        } else {
            const auto peaks = owner_.model_.sound(clip.id, from, sight.ticks_in(1.0),
                                                   static_cast<std::size_t>(shown.getWidth()));
            const float half = area.getHeight() / 2.0F;
            for (std::size_t n = 0; n < peaks.size(); ++n) {
                const float up = std::clamp(peaks[n].max, 0.0F, 1.0F) * half;
                const float down = std::clamp(-peaks[n].min, 0.0F, 1.0F) * half;
                marks.addWithoutMerging({static_cast<float>(shown.getX())
                                             + static_cast<float>(n),
                                         area.getCentreY() - std::max(up, 0.5F), 1.0F,
                                         std::max(up, 0.5F) + std::max(down, 0.5F)});
            }
        }
        g.fillRectList(marks);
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
    std::size_t edits_ = 0;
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

TimelineView::TimelineView(TimelineModel& model, GridModel& grid, MixerModel& mixer,
                           ModulationModel& modulation,
                           std::function<std::vector<engine::CvOutput>()> cv_outputs)
    : model_(model), grid_(grid), mixer_(mixer), modulation_(modulation),
      cv_outputs_(std::move(cv_outputs)), now_(model.now()), selections_(grid.selections()),
      ruler_(std::make_unique<Ruler>(*this)), heads_(std::make_unique<Heads>(*this)),
      clips_(std::make_unique<Clips>(*this)), line_(std::make_unique<PositionLine>()),
      row_height_(row_height_control())
{
    setOpaque(true);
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
    time_bar_.setTitle("Time");
    rows_bar_.setTitle("Rows");
    for (juce::ScrollBar* const bar : {&time_bar_, &rows_bar_}) {
        bar->setAutoHide(false);
        bar->addListener(this);
        addAndMakeVisible(*bar);
    }
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &loop_, &follow_, &all_, &counts_, ruler_.get(), &heads_clip_, clips_.get(),
             &row_height_}) {
        addAndMakeVisible(part);
    }
    heads_clip_.addAndMakeVisible(*heads_);
    addChildComponent(*line_);
    sync_rows();
    startTimerHz(refreshes_per_second);
}

TimelineView::~TimelineView()
{
    stopTimer();
}

double TimelineView::time_width() const
{
    return clips_->getWidth();
}

std::vector<layout::Mark> TimelineView::marks() const
{
    return look_.in_time ? layout::time_marks(look_.sight, time_width(), now_.tempo)
                         : layout::bar_marks(look_.sight, time_width(), now_.signature);
}

Tick TimelineView::snapped(Tick tick) const
{
    return layout::snapped(tick, look_.sight, now_.signature);
}

void TimelineView::show_layout(WindowLayout wanted)
{
    const auto& sizes =
        wanted == WindowLayout::perform ? layout::perform_sizes : layout::build_sizes;
    if (sizes != sizes_) {
        sizes_ = sizes;
        resized();
        repaint();
    }
}

void TimelineView::set_look(const TimelineLook& look)
{
    look_ = look;
    waits_ = false;
    counts_.follow(look_.in_time ? 2 : 1);
    place_rows();
    time_moved();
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
    g.fillRect(0, 0, sizes_.head_width, sizes_.rows_y() - 2);
    g.setColour(parts::to_juce(look::muted));
    g.setFont(parts::font(look::smallest_text));
    g.drawText("Row height", 10, getHeight() - bar_room, 62, bar_room,
               juce::Justification::centredLeft, false);
}

void TimelineView::resized()
{
    const int time_x = sizes_.head_width + gap;
    const int wide = std::max(0, getWidth() - time_x - bar_room);
    const int top = sizes_.rows_y();
    const int bottom = std::max(top, getHeight() - bar_room);
    ruler_->setBounds(time_x, 0, wide, top);
    heads_clip_.setBounds(0, top, sizes_.head_width, bottom - top);
    clips_->setBounds(time_x, top, wide, bottom - top);
    rows_bar_.setBounds(time_x + wide + (bar_room - bar_width) / 2, top, bar_width, bottom - top);
    time_bar_.setBounds(time_x, bottom + (bar_room - bar_width) / 2, wide, bar_width);
    row_height_.setBounds(72, bottom, 60, bar_room);

    auto switches = juce::Rectangle<int>(6, 11, sizes_.head_width - 12, 24);
    for (const auto& [button, width] : {std::pair{&loop_, 48}, {&follow_, 56}, {&all_, 68}}) {
        button->setBounds(switches.removeFromLeft(width));
        switches.removeFromLeft(5);
    }
    counts_.setBounds(switches.removeFromLeft(80));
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
    std::vector<int> heights;
    for (const Row& row : rows_) {
        heights.push_back(std::min(sizes_.row_height + look_.taller_of(static_cast<std::uint64_t>(row.track)),
                                   layout::most_row_height));
    }
    heights_ = layout::Rows(std::move(heights));
    heads_->setSize(sizes_.head_width, std::max(heights_.content_height(), 1));
    heads_->place();
    heads_->repaint();
    clips_->repaint();
    set_scroll(scroll_y_);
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
    clips_->repaint();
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
        const int top = sizes_.rows_y() - 6;
        line_->setBounds(clips_->getX() + static_cast<int>(std::lround(x)) - line_width / 2, top,
                         line_width, clips_->getBottom() - top);
    }
}

void TimelineView::show_all()
{
    const Tick least = 4 * now_.signature.ticks_per_bar();
    set_sight(layout::showing(0, std::max(model_.end(), least), time_width()), true);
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
    if (look_.follow && !waits_ && now_.playing) {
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
    } else {
        set_scroll(scroll_y_
                   - static_cast<int>(std::lround(wheel.deltaY * pixels_per_wheel_unit)));
    }
}

void TimelineView::scrollBarMoved(juce::ScrollBar* bar, double new_start)
{
    if (bar == &rows_bar_) {
        set_scroll(static_cast<int>(std::lround(new_start)));
    } else {
        set_sight({.first = new_start, .zoom = look_.sight.zoom}, true);
    }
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
    if (with.isPopupMenu()) {
        grid_.pick_track(*track);
    } else if (with.isCommandDown()) {
        grid_.toggle_track(*track);
    } else if (with.isShiftDown()) {
        grid_.select_tracks_to(*track);
    } else {
        grid_.select_track(*track);
    }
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
    if (now_.tempo != before.tempo || now_.signature != before.signature) {
        time_moved();
    } else if (now_.position != before.position) {
        place_line();
    }
    if (const auto loop = std::pair{model_.loop_range(), model_.loops()}; loop != seen_loop_) {
        seen_loop_ = loop;
        ruler_->repaint();
    }
    place_time_bar();
    show_state();
    heads_->show_state();
    clips_->repaint_changed();
}

} // namespace evenflow::app
