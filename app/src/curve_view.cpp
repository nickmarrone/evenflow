// SPDX-License-Identifier: AGPL-3.0-or-later

#include "curve_view.hpp"

#include "note_line.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace evenflow::app {

namespace layout = timeline_layout;

namespace {

constexpr float inset = 7.0F; // over the highest value and under the lowest
constexpr int reach = 7;      // how near the mouse takes a point or a line
constexpr float point_size = 8.0F;
constexpr int least_drag = 3;
constexpr double key_travel = 0.01;
constexpr double fine = 0.1;
constexpr int frame_room = 6; // between the curve and the frame around it
constexpr int grip_size = 8;
constexpr std::array<int, 8> cycle_choices{1, 2, 3, 4, 6, 8, 12, 16};
constexpr std::array<double, 4> tolerance_choices{0.005, 0.01, 0.02, 0.05};

} // namespace

// The fields for where a point is, open over it.
struct CurveView::Typing {
    engine::AutomationPoint point; // to find it again
    juce::TextEditor position;
    juce::TextEditor value;
};

CurveView::CurveView(Surroundings surroundings) : with_(std::move(surroundings))
{
    setOpaque(true);
    setWantsKeyboardFocus(true);
}

CurveView::~CurveView() = default;

void CurveView::show(const Shown& shown)
{
    if (shown == shown_ && shown.points == editor_.points()) {
        return;
    }
    if (editor_.dragging() && shown.points == shown_.points) {
        shown_ = shown; // what is dragged is not kept yet
        repaint();
        return;
    }
    shown_ = shown;
    editor_.show(shown.points, shown.range, shown.level);
    repaint();
}

// ---- Where things are --------------------------------------------------------------------

double CurveView::x_of(Tick tick) const
{
    const auto at = static_cast<double>(tick);
    return std::clamp(with_.x_of ? with_.x_of(at) : with_.sight().x_of(at), -1.0e6, 1.0e6);
}

CurveView::Tick CurveView::tick_at(int x) const
{
    return nearest_tick(x);
}

CurveView::Tick CurveView::nearest_tick(double x) const
{
    return static_cast<Tick>(
        std::llround(with_.tick_at ? with_.tick_at(x) : with_.sight().tick_at(x)));
}

float CurveView::y_of(double travel) const
{
    const float room = std::max(static_cast<float>(getHeight()) - 2.0F * inset, 1.0F);
    return inset + static_cast<float>(1.0 - travel) * room;
}

double CurveView::travel_in(double points) const
{
    return points / std::max(static_cast<double>(getHeight()) - 2.0 * static_cast<double>(inset), 1.0);
}

double CurveView::travel_at(int y) const
{
    return std::clamp(1.0 - travel_in(y - static_cast<double>(inset)), 0.0, 1.0);
}

juce::Rectangle<int> CurveView::bounds_of(std::size_t point) const
{
    const auto x = static_cast<float>(x_of(editor_.points()[point].tick));
    return juce::Rectangle<float>(point_size, point_size)
        .withCentre({x, y_of(editor_.travel_of(point))})
        .getSmallestIntegerContainer();
}

std::optional<std::size_t> CurveView::point_at(juce::Point<int> at) const
{
    std::optional<std::size_t> nearest;
    double best = reach + 0.5;
    const Points& points = editor_.points();
    const Tick first = tick_at(at.x - reach - 1);
    const Tick last = tick_at(at.x + reach + 1);
    for (auto n = static_cast<std::size_t>(
             std::ranges::lower_bound(points, first, {}, &engine::AutomationPoint::tick)
             - points.begin());
         n < points.size() && points[n].tick <= last; ++n) {
        const double away = std::hypot(x_of(points[n].tick) - at.x,
                                       static_cast<double>(y_of(editor_.travel_of(n))) - at.y);
        if (away <= best) {
            best = away;
            nearest = n;
        }
    }
    return nearest;
}

std::optional<std::size_t> CurveView::line_at(juce::Point<int> at) const
{
    const Tick tick = tick_at(at.x);
    const Points& points = editor_.points();
    const auto next = std::ranges::upper_bound(points, tick, {}, &engine::AutomationPoint::tick);
    if (next == points.begin()
        || std::abs(y_of(editor_.travel_at(tick)) - static_cast<float>(at.y)) > reach) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(next - points.begin()) - 1;
}

std::optional<juce::Rectangle<int>> CurveView::frame_bounds() const
{
    const auto frame = editor_.frame();
    if (!frame) {
        return std::nullopt;
    }
    return juce::Rectangle<double>::leftTopRightBottom(
               x_of(frame->time.from), static_cast<double>(y_of(frame->high)),
               x_of(frame->time.to), static_cast<double>(y_of(frame->low)))
        .toNearestInt()
        .expanded(0, frame_room);
}

std::vector<CurveView::Grip> CurveView::grips() const
{
    const auto frame = frame_bounds();
    if (!frame) {
        return {};
    }
    const auto at = [](juce::Point<int> centre) {
        return juce::Rectangle<int>(grip_size, grip_size).withCentre(centre);
    };
    using Handle = PointEditor::Handle;
    return {{Handle::start_corner, "Skew at the start", at(frame->getTopLeft())},
            {Handle::end_corner, "Skew at the end", at(frame->getTopRight())},
            {Handle::start, "Stretch at the start",
             at({frame->getX(), std::max(frame->getCentreY(), frame->getY() + grip_size)})},
            {Handle::end, "Stretch at the end",
             at({frame->getRight(), std::max(frame->getCentreY(), frame->getY() + grip_size)})},
            {Handle::top, "Scale from below", at({frame->getCentreX(), frame->getY()})},
            {Handle::bottom, "Scale from above", at({frame->getCentreX(), frame->getBottom()})}};
}

std::optional<CurveView::Grip> CurveView::grip_at(juce::Point<int> at) const
{
    for (const Grip& grip : grips()) {
        if (grip.bounds.expanded(2).contains(at)) {
            return grip;
        }
    }
    return std::nullopt;
}

std::string CurveView::text_of(std::size_t point) const
{
    const engine::AutomationPoint& at = editor_.points()[point];
    return with_.position_text(at.tick) + ", " + with_.value_text(at.value);
}

// ---- Painting ----------------------------------------------------------------------------

juce::Path CurveView::line(int from_x, int to_x) const
{
    const Points& points = editor_.points();
    juce::Path path;
    const auto start = static_cast<float>(from_x);
    const auto end = static_cast<float>(to_x);
    path.startNewSubPath(start, y_of(editor_.travel_at(tick_at(from_x))));
    const Tick first = tick_at(from_x);
    for (auto next = static_cast<std::size_t>(
             std::ranges::upper_bound(points, first, {}, &engine::AutomationPoint::tick)
             - points.begin());
         next < points.size(); ++next) {
        const auto x = static_cast<float>(x_of(points[next].tick));
        const float shown_x = std::min(x, end);
        const float y = y_of(editor_.travel_of(next));
        if (next == 0 || editor_.holds(next - 1)) {
            path.lineTo(shown_x, path.getCurrentPosition().y);
        } else if (points[next - 1].curve != 0.0) {
            for (float at = path.getCurrentPosition().x + 2.0F; at < shown_x; at += 2.0F) {
                path.lineTo(at, y_of(editor_.travel_at(nearest_tick(static_cast<double>(at)))));
            }
        }
        if (x > end) {
            // Up to the edge.
            if (next > 0) {
                path.lineTo(end, y_of(editor_.travel_at(tick_at(to_x))));
            }
            return path;
        }
        path.lineTo(x, y);
    }
    path.lineTo(end, path.getCurrentPosition().y);
    return path;
}

void CurveView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::well));
    g.setColour(parts::to_juce(look::line));
    for (const layout::Mark& mark : with_.marks()) {
        g.fillRect(static_cast<float>(mark.x), 0.0F, 1.0F, static_cast<float>(getHeight()));
    }
    if (shown_.middle) {
        g.fillRect(0.0F, y_of(0.5) - 0.5F, static_cast<float>(getWidth()), 1.0F);
    }
    for (const ClipCurvesModel::NoteLine& other : shown_.others) {
        g.setColour(parts::to_juce(other.selected ? look::ink : look::muted)
                        .withAlpha(other.selected ? 0.8F : 0.5F));
        g.strokePath(
            note_line(
                other.curves, other.kind, other.to - other.from,
                [&](Tick tick) { return static_cast<float>(x_of(other.from + tick)); },
                [&](double value) {
                    return y_of(std::clamp(shown_.range.travel_of_setting(value), 0.0, 1.0));
                }),
            juce::PathStrokeType(other.selected ? 1.4F : 1.0F));
    }
    juce::Graphics::ScopedSaveState whole(g);
    if (shown_.within) { // its line goes no further than the note
        const auto left = juce::roundToInt(x_of(shown_.within->first));
        const auto right = juce::roundToInt(x_of(shown_.within->second));
        g.setColour(parts::dim());
        g.fillRect(0, 0, left, getHeight());
        g.fillRect(right, 0, std::max(0, getWidth() - right), getHeight());
        g.reduceClipRegion(left - 6, 0, right - left + 12, getHeight());
    }
    const auto shown = g.getClipBounds();
    const look::Colour own = shown_.colour.value_or(look::ink);
    const bool full = shown_.counts && !shown_.waits;
    const juce::Path path = line(shown.getX() - 4, shown.getRight() + 4);
    const bool held = shown_.hand.has_value();
    g.setColour(parts::to_juce(full || held ? own : look::muted));
    if (shown_.waits || editor_.points().empty()) {
        constexpr std::array<float, 2> dashes{5.0F, 4.0F};
        juce::Path dashed;
        juce::PathStrokeType(1.4F).createDashedStroke(dashed, path, dashes.data(), 2);
        g.fillPath(dashed);
    } else {
        g.strokePath(path, juce::PathStrokeType(full ? 2.0F : 1.4F));
    }
    if (held) {
        g.setColour(parts::to_juce(look::live));
        const double travel =
            std::clamp(shown_.range.travel_of_setting(*shown_.hand), 0.0, 1.0);
        g.fillRect(0.0F, y_of(travel) - 1.25F, static_cast<float>(getWidth()), 2.5F);
    }
    for (std::size_t n = 0; n < editor_.points().size(); ++n) {
        const auto area = bounds_of(n).toFloat().withSizeKeepingCentre(point_size, point_size);
        if (!area.expanded(4.0F).intersects(shown.toFloat())) {
            continue;
        }
        const auto ink = parts::to_juce(full || held ? own : look::muted);
        g.setColour(parts::to_juce(look::well));
        g.fillEllipse(area);
        g.setColour(ink);
        if (full) {
            g.fillEllipse(area);
        } else {
            g.drawEllipse(area.reduced(0.8F), 1.6F);
        }
        if (editor_.is_selected(n) && !editor_.frame()) { // which is around them
            g.setColour(parts::to_juce(look::ink));
            g.drawRect(area.expanded(3.5F), 1.5F);
        }
    }
    if (const auto frame = frame_bounds()) {
        g.setColour(parts::to_juce(look::ink).withAlpha(0.08F));
        g.fillRect(frame->getX(), 0, frame->getWidth(), getHeight());
        g.setColour(parts::to_juce(look::ink));
        g.drawRect(*frame, 1);
        for (const Grip& grip : grips()) {
            g.setColour(parts::to_juce(look::ink));
            g.fillRect(grip.bounds);
            g.setColour(parts::to_juce(look::well));
            g.drawRect(grip.bounds, 1);
        }
    } else if (const auto& time = editor_.time()) {
        g.setColour(parts::to_juce(look::ink).withAlpha(0.08F));
        g.fillRect(static_cast<float>(x_of(time->from)), 0.0F,
                   static_cast<float>(x_of(time->to) - x_of(time->from)),
                   static_cast<float>(getHeight()));
    }
    if (hold_ == Hold::points && pressed_ && !editor_.selected().empty()) {
        // What it is at, beside it.
        const std::size_t n = editor_.selected().size() > *pressed_ ? editor_.selected()[*pressed_]
                                                                    : editor_.selected().front();
        const juce::String said = utf8(text_of(n));
        const auto font = parts::font(look::usual_text, parts::Weight::semi_bold);
        auto area = juce::Rectangle<int>(juce::roundToInt(parts::width_of(said, font)) + 12, 18)
                        .withPosition(bounds_of(n).getTopRight() + juce::Point<int>(4, -18));
        area = area.constrainedWithin(getLocalBounds());
        g.setColour(parts::to_juce(look::ink));
        g.fillRoundedRectangle(area.toFloat(), 3.0F);
        g.setColour(parts::to_juce(look::ink_on_light));
        g.setFont(font);
        g.drawText(said, area, juce::Justification::centred, false);
    }
    if (hold_ == Hold::rectangle) {
        const auto area = juce::Rectangle<int>(from_, to_);
        g.setColour(parts::to_juce(look::ink).withAlpha(0.12F));
        g.fillRect(area);
        g.setColour(parts::to_juce(look::ink));
        g.drawRect(area, 1);
    }
}

std::vector<PaintedPart> CurveView::painted_parts() const
{
    std::vector<PaintedPart> parts;
    for (std::size_t n = 0; n < editor_.points().size(); ++n) {
        const auto bounds = bounds_of(n);
        if (!bounds.intersects(getLocalBounds())) {
            continue;
        }
        const engine::AutomationPoint& point = editor_.points()[n];
        parts.push_back({.role = "point", .name = utf8(with_.position_text(point.tick)),
                         .value = utf8(with_.value_text(point.value))
                                  + (point.hold ? juce::String(", holds") : juce::String())
                                  + (point.curve != 0.0 ? ", bent" : ""),
                         .bounds = bounds, .selected = editor_.is_selected(n)});
    }
    if (const auto& time = editor_.time()) {
        const auto left = juce::roundToInt(x_of(time->from));
        parts.push_back({.role = "time selection", .name = "Time selected",
                         .value = utf8(with_.position_text(time->from) + " to "
                                       + with_.position_text(time->to)),
                         .bounds = {left, 0, juce::roundToInt(x_of(time->to)) - left,
                                    getHeight()}});
    }
    for (const Grip& grip : grips()) {
        parts.push_back({.role = "handle", .name = grip.name, .value = {}, .bounds = grip.bounds});
    }
    if (shown_.hand) {
        const double travel =
            std::clamp(shown_.range.travel_of_setting(*shown_.hand), 0.0, 1.0);
        parts.push_back({.role = "hand", .name = "Held at",
                         .value = utf8(with_.value_text(*shown_.hand)),
                         .bounds = {0, juce::roundToInt(y_of(travel)) - 1, getWidth(), 3}});
    }
    return parts;
}

std::optional<juce::Rectangle<int>> CurveView::focus_within() const
{
    if (!editor_.selected().empty()) {
        const auto bounds =
            bounds_of(editor_.selected().front()).expanded(4).getIntersection(getLocalBounds());
        if (!bounds.isEmpty()) {
            return bounds;
        }
    }
    return getLocalBounds();
}

std::unique_ptr<juce::AccessibilityHandler> CurveView::createAccessibilityHandler()
{
    return handler_for_parts(*this, [this] {
        const auto& selected = editor_.selected();
        if (selected.empty()) {
            const auto count = static_cast<int>(editor_.points().size());
            return juce::String(count) + (count == 1 ? " point" : " points");
        }
        const juce::String first = utf8(text_of(selected.front()));
        return selected.size() == 1
                   ? first
                   : juce::String(static_cast<int>(selected.size())) + " points from " + first;
    });
}

// ---- Edits -------------------------------------------------------------------------------

void CurveView::told()
{
    repaint();
    if (auto* const handler = getAccessibilityHandler()) {
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
    }
}

void CurveView::keep(bool changed, const char* name)
{
    if (changed) {
        with_.keep(editor_.points(), name);
    }
    told();
}

void CurveView::open_menu(std::optional<std::size_t> point)
{
    juce::PopupMenu menu;
    const juce::Component::SafePointer<CurveView> self(this);
    if (point) {
        const auto& all = editor_.points();
        const bool holds = all[*point].hold;
        menu.addItem("Hold", shown_.range.steps < 2, holds || shown_.range.steps > 1,
                     [self, holds] {
                         if (self != nullptr) {
                             self->keep(self->editor_.set_hold(!holds), "Hold");
                         }
                     });
        menu.addItem("Straight Line", all[*point].curve != 0.0, false, [self, point] {
            if (self != nullptr) {
                self->keep(self->editor_.straighten(*point), "Bend Line");
            }
        });
        menu.addItem("Type Position and Value...", [self, point] {
            if (self != nullptr) {
                self->type_point(*point);
            }
        });
        menu.addSeparator();
        menu.addItem(editor_.selected().size() > 1 ? "Delete Points" : "Delete Point", [self] {
            if (self != nullptr) {
                self->keep(self->editor_.remove_selected(), "Delete Points");
            }
        });
    } else {
        menu.addItem("Select All Points", !editor_.points().empty(), false, [self] {
            if (self != nullptr) {
                self->editor_.select_all();
                self->told();
            }
        });
    }
    add_commands(menu);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
}

void CurveView::add_commands(juce::PopupMenu& menu)
{
    const juce::Component::SafePointer<CurveView> self(this);
    const auto add = [&self](juce::PopupMenu& to, const juce::String& name, bool active,
                             std::function<void(CurveView&)> act) {
        to.addItem(name, active, false, [self, act = std::move(act)] {
            if (self != nullptr) {
                act(*self);
            }
        });
    };
    const bool any = editor_.copied().has_value();
    menu.addSeparator();
    add(menu, "Cut", any, [](CurveView& view) { view.cut(); });
    add(menu, "Copy", any, [](CurveView& view) { view.copy(); });
    add(menu, "Paste", with_.copied() != nullptr, [](CurveView& view) { view.paste(); });
    add(menu, "Duplicate", editor_.time() && any, [](CurveView& view) {
        view.keep(view.editor_.duplicate(), "Duplicate Points");
    });
    menu.addSeparator();

    using Shape = engine::AutomationShape;
    juce::PopupMenu shapes;
    const auto fill = [](Shape shape, int cycles) {
        return [shape, cycles](CurveView& view) {
            view.keep(view.editor_.insert_shape(shape, cycles), "Insert Shape");
        };
    };
    add(shapes, "Line", true, fill(Shape::line, 1));
    for (const auto& [shape, name] :
         {std::pair{Shape::sine, "Sine"}, {Shape::triangle, "Triangle"},
          {Shape::ramp_up, "Ramp Up"}, {Shape::ramp_down, "Ramp Down"},
          {Shape::square, "Square"}}) {
        juce::PopupMenu cycles;
        for (const int count : cycle_choices) {
            add(cycles, count == 1 ? juce::String("1 cycle") : juce::String(count) + " cycles",
                true, fill(shape, count));
        }
        shapes.addSubMenu(name, cycles);
    }
    // Without a stretch of time there is nothing to fill.
    menu.addSubMenu("Insert Shape", shapes, editor_.time().has_value());
    juce::PopupMenu tolerances;
    for (const double tolerance : tolerance_choices) {
        add(tolerances, "Within " + juce::String(tolerance * 100.0) + " %", true,
            [tolerance](CurveView& view) {
                view.keep(view.editor_.simplify(tolerance), "Simplify");
            });
    }
    menu.addSubMenu("Simplify", tolerances, editor_.points().size() > 1);
}

void CurveView::copy()
{
    if (auto copied = editor_.copied()) {
        with_.copy(std::move(*copied));
        with_.say({});
    } else {
        with_.say("Select points or time in the lane first.");
    }
}

void CurveView::cut()
{
    copy();
    keep(editor_.remove_selected(), "Cut Points");
}

void CurveView::paste()
{
    if (const PointEditor::Copied* const copied = with_.copied()) {
        const auto& time = editor_.time();
        keep(editor_.paste(*copied, time ? time->from : with_.position()), "Paste Points");
    } else {
        with_.say("No points have been copied yet.");
    }
}

void CurveView::type_point(std::size_t point)
{
    end_typing(false);
    if (point >= editor_.points().size()) {
        return;
    }
    typing_ = std::make_unique<Typing>();
    typing_->point = editor_.points()[point];
    const auto open = [this](juce::TextEditor& field, const char* title, const std::string& text) {
        field.setTitle(title);
        field.setTooltip(title);
        field.setText(utf8(text), false);
        field.selectAll();
        field.onReturnKey = [this] { end_typing(true); };
        field.onEscapeKey = [this] { end_typing(false); };
        field.onFocusLost = [this] {
            // It may be on its way to the other.
            juce::MessageManager::callAsync(
                [self = juce::Component::SafePointer<CurveView>(this)] {
                    if (self != nullptr && self->typing_ != nullptr
                        && !self->typing_->position.hasKeyboardFocus(true)
                        && !self->typing_->value.hasKeyboardFocus(true)) {
                        self->end_typing(true);
                    }
                });
        };
        addAndMakeVisible(field);
    };
    open(typing_->position, "Position of the point", with_.position_text(typing_->point.tick));
    open(typing_->value, "Value of the point", with_.value_text(typing_->point.value));
    auto area = juce::Rectangle<int>(164, 22)
                    .withPosition(bounds_of(point).getBottomRight() + juce::Point<int>(4, 2))
                    .constrainedWithin(getLocalBounds());
    typing_->position.setBounds(area.removeFromLeft(80));
    area.removeFromLeft(4);
    typing_->value.setBounds(area);
    typing_->position.grabKeyboardFocus();
}

void CurveView::end_typing(bool take)
{
    if (typing_ == nullptr) {
        return;
    }
    // Taken out first, and destroyed after its own callback returns.
    auto typing = std::shared_ptr<Typing>(std::move(typing_));
    removeChildComponent(&typing->position);
    removeChildComponent(&typing->value);
    juce::MessageManager::callAsync([typing] {});
    if (take) {
        const auto at = std::ranges::find(editor_.points(), typing->point);
        const std::string position = typing->position.getText().trim().toStdString();
        const std::string value = typing->value.getText().trim().toStdString();
        // What was not touched stays exactly as it is.
        const auto tick = position == with_.position_text(typing->point.tick)
                              ? std::optional(typing->point.tick)
                              : with_.position_of(position);
        const auto to = value == with_.value_text(typing->point.value)
                            ? std::optional(typing->point.value)
                            : with_.value_of(value);
        if (!tick) {
            with_.say("Type a position such as 5.1, the first beat of bar 5.");
        } else if (!to) {
            with_.say("That is no value of this parameter.");
        } else if (at != editor_.points().end()) {
            keep(editor_.set(static_cast<std::size_t>(at - editor_.points().begin()), *tick, *to),
                 "Move Points");
        }
    }
    grabKeyboardFocus();
    repaint();
}

// ---- The mouse ---------------------------------------------------------------------------

void CurveView::mouseMove(const juce::MouseEvent& event)
{
    const auto at = event.getPosition();
    const auto on_line = [&] {
        const auto line = event.mods.isAltDown() ? line_at(at) : std::nullopt;
        return line && !editor_.holds(*line);
    };
    using Handle = PointEditor::Handle;
    if (with_.draws()) {
        setMouseCursor(juce::MouseCursor::CrosshairCursor);
        return;
    }
    if (const auto grip = grip_at(at)) {
        setMouseCursor(grip->handle == Handle::start || grip->handle == Handle::end
                           ? juce::MouseCursor::LeftRightResizeCursor
                           : juce::MouseCursor::UpDownResizeCursor);
        return;
    }
    setMouseCursor(point_at(at) ? juce::MouseCursor::DraggingHandCursor
                   : on_line()  ? juce::MouseCursor::UpDownResizeCursor
                                : juce::MouseCursor::NormalCursor);
}

void CurveView::mouseDown(const juce::MouseEvent& event)
{
    end_typing(true);
    grabKeyboardFocus();
    from_ = event.getPosition();
    to_ = from_;
    from_tick_ = tick_at(event.x);
    last_y_ = event.y;
    up_ = 0.0;
    in_time_ = false;
    pressed_ = point_at(from_);
    hold_ = Hold::none;
    if (event.mods.isPopupMenu()) {
        if (pressed_ && !editor_.is_selected(*pressed_)) {
            editor_.select(*pressed_);
            told();
        }
        open_menu(pressed_);
        return;
    }
    beginDragAutoRepeat(40); // so that it goes on past the edges
    if (with_.draws()) {
        const Tick step = with_.step();
        editor_.begin_draw(event.mods.isAltDown() || step <= 1 ? std::nullopt
                                                               : std::optional(step));
        hold_ = Hold::stroke;
        draw_to(event);
        return;
    }
    hold_ = Hold::pressed;
    if (const auto grip = grip_at(from_)) {
        editor_.begin_frame(grip->handle);
        const auto& time = *editor_.time();
        from_tick_ = grip->handle == PointEditor::Handle::start ? time.from : time.to;
        hold_ = Hold::frame;
    }
}

void CurveView::draw_to(const juce::MouseEvent& event)
{
    editor_.draw(tick_at(event.x), travel_at(event.y));
    if (!editor_.dragging()) {
        hold_ = Hold::none; // it changed underneath
    }
    repaint();
}

void CurveView::mouseDrag(const juce::MouseEvent& event)
{
    if (hold_ == Hold::none) {
        return;
    }
    if (hold_ == Hold::pressed) {
        if (event.getDistanceFromDragStart() < least_drag) {
            return;
        }
        if (pressed_) {
            const Points before = editor_.points();
            editor_.begin_move(*pressed_);
            // Which of those selected it is: that stays, whatever they are moved over.
            const auto& selected = editor_.selected();
            pressed_ = static_cast<std::size_t>(std::ranges::find(selected, *pressed_)
                                                - selected.begin());
            from_tick_ = before[selected[*pressed_]].tick;
            hold_ = Hold::points;
        } else if (const auto line = event.mods.isAltDown() ? line_at(from_) : std::nullopt) {
            editor_.begin_bend(*line);
            hold_ = editor_.dragging() ? Hold::line : Hold::none;
        } else {
            hold_ = Hold::rectangle;
        }
    }
    if (const int past = event.x < 0 ? event.x : std::max(event.x - getWidth(), 0);
        past != 0 && hold_ != Hold::line) {
        with_.go_along(std::clamp(past, -60, 60));
    }
    if (hold_ == Hold::stroke) {
        draw_to(event);
        return;
    }
    up_ += travel_in(last_y_ - event.y) * (event.mods.isShiftDown() ? fine : 1.0);
    last_y_ = event.y;
    if (hold_ == Hold::points) {
        in_time_ |= std::abs(event.x - from_.x) >= least_drag;
        Tick by = 0;
        if (in_time_) {
            const Tick to = tick_at(event.x) - tick_at(from_.x) + from_tick_;
            by = (event.mods.isAltDown() ? to : with_.snapped(to)) - from_tick_;
        }
        editor_.drag(by, up_);
        if (!editor_.dragging()) {
            hold_ = Hold::none;
        }
    } else if (hold_ == Hold::line) {
        editor_.drag(0, up_);
    } else if (hold_ == Hold::frame) {
        const Tick to = tick_at(event.x) - tick_at(from_.x) + from_tick_;
        editor_.drag((event.mods.isAltDown() ? to : with_.snapped(to)) - from_tick_, up_);
        if (!editor_.dragging()) {
            hold_ = Hold::none;
        }
    } else if (hold_ == Hold::rectangle) {
        to_ = event.getPosition();
    }
    repaint();
}

void CurveView::mouseUp(const juce::MouseEvent& event)
{
    const Hold held = std::exchange(hold_, Hold::none);
    const bool more = event.mods.isCommandDown();
    if (held == Hold::pressed) {
        if (!pressed_) {
            editor_.clear_selection();
        } else if (event.mods.isShiftDown()) {
            editor_.select_up_to(*pressed_);
        } else {
            editor_.select(*pressed_, more);
        }
    } else if (held == Hold::points) {
        keep(editor_.finish_drag(), "Move Points");
    } else if (held == Hold::line) {
        keep(editor_.finish_drag(), "Bend Line");
    } else if (held == Hold::frame) {
        keep(editor_.finish_drag(), "Shape Points");
    } else if (held == Hold::stroke) {
        keep(editor_.finish_drag(), "Draw Automation");
    } else if (held == Hold::rectangle) {
        const auto [left, right] = std::minmax(from_.x, to_.x);
        const auto [top, bottom] = std::minmax(from_.y, to_.y);
        editor_.select_within(tick_at(left), tick_at(right), travel_at(bottom), travel_at(top),
                              more || event.mods.isShiftDown());
        // The time under it too, which can be there without a point.
        const auto line = [&](int x) {
            const Tick tick = std::max<Tick>(tick_at(x), 0);
            return event.mods.isAltDown() ? tick : with_.snapped(tick);
        };
        editor_.select_time(line(left), line(right));
    }
    told();
}

void CurveView::mouseDoubleClick(const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu() || with_.draws()) {
        return;
    }
    if (hold_ == Hold::frame) {
        editor_.cancel_drag();
    }
    hold_ = Hold::none; // the button is still down
    const auto at = event.getPosition();
    const bool alt = event.mods.isAltDown();
    if (const auto point = point_at(at)) {
        keep(editor_.remove(*point), "Delete Points");
    } else if (const auto line = alt ? line_at(at) : std::nullopt) {
        keep(editor_.straighten(*line), "Bend Line");
    } else {
        const Tick tick = std::max<Tick>(tick_at(at.x), 0);
        keep(editor_.add(alt ? tick : with_.snapped(tick), travel_at(at.y)), "Add Point");
    }
}

// ---- The keys ----------------------------------------------------------------------------

bool CurveView::keyPressed(const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    const bool command = mods.isCommandDown();
    const auto& selected = editor_.selected();
    if (key == juce::KeyPress::escapeKey) {
        if (hold_ != Hold::none) {
            hold_ = Hold::none;
            editor_.cancel_drag();
        } else if (!selected.empty() || editor_.time()) {
            editor_.clear_selection();
        } else {
            return false;
        }
        told();
        return true;
    }
    if (hold_ != Hold::none) {
        return true;
    }
    if (key == juce::KeyPress('a', juce::ModifierKeys::commandModifier, 0)) {
        editor_.select_all();
        told();
        return true;
    }
    for (const auto& [letter, act] :
         {std::pair{'c', &CurveView::copy}, {'x', &CurveView::cut}, {'v', &CurveView::paste}}) {
        if (key == juce::KeyPress(letter, juce::ModifierKeys::commandModifier, 0)) {
            (this->*act)();
            return true;
        }
    }
    if (key == juce::KeyPress('d', juce::ModifierKeys::commandModifier, 0)) {
        keep(editor_.duplicate(), "Duplicate Points");
        return true;
    }
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) {
        // Always ours while the keys are here: a clip or a track is elsewhere.
        keep(editor_.remove_selected(), "Delete Points");
        return true;
    }
    if (is_menu_key(key)) {
        const auto at = focus_within().value_or(getLocalBounds()).getCentre();
        key_mouse::open_menu(*this, at);
        return true;
    }
    if (key.isKeyCode(juce::KeyPress::returnKey)) {
        key_mouse::keys_went();
        if (command) {
            const Tick after = selected.empty()
                                   ? std::max<Tick>(tick_at(0), 0)
                                   : editor_.points()[selected.back()].tick + with_.step();
            const Tick tick = with_.snapped(after);
            keep(editor_.add(tick, editor_.travel_at(tick)), "Add Point");
        } else if (!selected.empty()) {
            type_point(selected.front());
        }
        return true;
    }
    const auto way = arrow_of(key);
    if (!way) {
        return false;
    }
    if (way->y != 0 && selected.empty()) {
        return false; // on to the next row
    }
    key_mouse::keys_went();
    if (command || selected.empty()) {
        editor_.select_next(way->x > 0 || way->y > 0);
        told();
        return true;
    }
    const double up = shown_.range.steps > 1
                          ? 1.0 / static_cast<double>(shown_.range.steps - 1)
                          : key_travel * (mods.isShiftDown() ? fine : 1.0);
    keep(editor_.move_selected(way->x * with_.step(), -way->y * up), "Move Points");
    return true;
}

} // namespace evenflow::app
