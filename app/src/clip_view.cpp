// SPDX-License-Identifier: AGPL-3.0-or-later

#include "clip_view.hpp"

#include "colour_menu.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include "keyboard_focus.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 20;
constexpr int margin = 6;
constexpr int padding = 12;
constexpr int gap = 6;
constexpr int column_gap = 16;
constexpr int usual_heading = 24;
constexpr int narrow_heading = 20; // under the tabs of a MIDI clip
constexpr int row_height = 28;
constexpr int cell_height = 32;
constexpr int button_height = 26;
constexpr int message_height = 34;
// The columns of settings; the waveform or the note editor has the rest.
constexpr int clip_width = 140;
constexpr int plays_width = 120;
constexpr int stretch_width = 182;
constexpr int groove_width = 140; // in Slices
constexpr auto tempo_tip = "The tempo the clip's Anchors imply, in BPM; type one to re-stretch";
constexpr int launch_width = 184;
constexpr int velocity_width = 96;
constexpr int curve_width = 56; // beside the length of a fade
// Over the waveform: the ruler, and the strip that shows what loops.
constexpr int ruler_height = 18;
// Zoomed as near as it goes, a peak of the overview is so wide.
constexpr double widest_peak = 4.0;
constexpr double zoom_per_wheel_unit = 8.0;
constexpr double pixels_per_wheel_unit = 240.0;
constexpr double zoom_per_key = 1.5;
// The bar that says which part is in sight.
constexpr int sight_height = 3;
// How near a click must be to an Anchor line to take hold of it, in pixels.
constexpr int anchor_grab = 5;
// The marks of transients, at the top of the waveform; a little more of it is for the mouse.
constexpr int transient_height = 9;
constexpr int transient_grab_height = 14;
// "Transients" in the bar over the waveform, and its Sensitivity beside it.
constexpr int transients_width = 74;
constexpr int sensitivity_width = 156;
constexpr int least_sensitivity_width = 120;
// How near to a transient a place that is chosen snaps to it (AUD-59).
constexpr int snap_reach = 8;

int settings_width(const ClipModel::View& view)
{
    const bool sliced = !view.midi && view.stretch_mode == engine::StretchMode::slices;
    return 2 * padding + clip_width + plays_width + launch_width + 2 * column_gap
           + (view.midi ? 0 : stretch_width + column_gap)
           + (sliced ? groove_width + column_gap : 0);
}

ControlSpec percent(double least, double most, double usual)
{
    return {.min = least, .max = most, .default_value = usual, .unit = "%", .decimals = 0};
}

} // namespace

// ---- The waveform ------------------------------------------------------------

bool ClipView::can_quantize() const
{
    return quantize_.isShowing();
}

void ClipView::quantize()
{
    done(model_.quantize(view_.target,
                         static_cast<std::size_t>(quantize_step_.getSelectedId() - 1), strength_,
                         part_or_all()));
}

void ClipView::Waveform::show(const ClipModel::View& view)
{
    if (view.offline_reason != offline_) {
        offline_ = view.offline_reason;
        repaint();
    }
    const auto width = static_cast<std::size_t>(std::max(0, getWidth()));
    if (!(view.target == zoomed_of_)) {
        zoomed_of_ = view.target;
        zoom_.show_all();
    }
    zoom_.set_size(getWidth(), view.overview ? widest_peak * static_cast<double>(view.overview->peak_count())
                                                   / std::max(1, getWidth())
                                             : 1.0);
    // Of the file; a reversed clip shows it from its end.
    const double from = view.reversed ? 1.0 - zoom_.to() : zoom_.from();
    const double to = view.reversed ? 1.0 - zoom_.from() : zoom_.to();
    const bool other =
        view.overview != overview_ || trace_.width() != width || !trace_.shows(from, to);
    overview_ = view.overview;
    if (other) {
        trace_.reset(overview_ ? overview_->channel_count() : 0,
                     overview_ ? overview_->peak_count() : 0, width, from, to);
        repaint();
    }
    const auto chosen = owner_.chosen_ ? std::optional(owner_.chosen_->position) : std::nullopt;
    if (!(view.markers == markers_) || view.loop != loop_ || view.anchors != anchors_
        || view.transients != transients_ || view.cuts != cuts_ || view.seen_colour != colour_ || chosen != chosen_) {
        markers_ = view.markers;
        loop_ = view.loop;
        anchors_ = view.anchors;
        transients_ = view.transients;
        cuts_ = view.cuts;
        colour_ = view.seen_colour;
        chosen_ = chosen;
        repaint();
    }
    if (handles_.place({.start = x_of(view.markers.start),
                        .end = x_of(view.markers.end),
                        .loop_start = x_of(view.markers.loop_start),
                        .loop_end = x_of(view.markers.loop_end),
                        .loop = view.loop})) {
        repaint(handles_area());
    }
    if (auto ruler = owner_.model_.ruler(
            view.target, zoom_.whole_width(),
            zoom_.shows_all() ? std::nullopt
                              : std::optional(ClipModel::Part{zoom_.from(), zoom_.to()}));
        ruler != ruler_) {
        ruler_ = std::move(ruler);
        repaint();
    }
    const auto playing = view.playing ? std::optional(x_of(*view.playing)) : std::nullopt;
    if (playing != playing_x_) {
        for (const auto& x : {playing, playing_x_}) {
            if (x) {
                repaint(*x - 2, 0, 5, getHeight());
            }
        }
        playing_x_ = playing;
    }
    if (view.reversed != reversed_) {
        reversed_ = view.reversed;
        repaint();
    }
    if (overview_) {
        if (const auto changed = trace_.update(*overview_)) {
            const auto first = static_cast<int>(changed->first);
            const auto last = static_cast<int>(changed->last);
            repaint(reversed_ ? getWidth() - last : first, 0, last - first, getHeight());
        }
    }
}

juce::Rectangle<int> ClipView::Waveform::handles_area() const
{
    return {0, ruler_height, getWidth(), RegionHandles::height};
}

juce::Rectangle<int> ClipView::Waveform::wave_area() const
{
    return getLocalBounds().withTrimmedTop(ruler_height + RegionHandles::height);
}

void ClipView::Waveform::zoomed(bool changed)
{
    if (changed) {
        show(owner_.view_);
        owner_.curves_.refresh(); // which goes along
        repaint();
    }
}

void ClipView::Waveform::mouseWheelMove(const juce::MouseEvent& event,
                                        const juce::MouseWheelDetails& wheel)
{
    const double turned =
        static_cast<double>(std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY);
    if (event.mods.isCommandDown()) {
        zoomed(zoom_.zoom_by(std::pow(zoom_per_wheel_unit, turned), event.x));
    } else if (zoom_.shows_all()) {
        juce::Component::mouseWheelMove(event, wheel);
    } else {
        scroll_by(juce::roundToInt(-turned * pixels_per_wheel_unit));
    }
}

void ClipView::Waveform::mouseMove(const juce::MouseEvent& event)
{
    const auto edge = handles_.edge_at(event.getPosition(), handles_area());
    setMouseCursor(edge ? RegionHandles::cursor_over(*edge)
                        : juce::MouseCursor(juce::MouseCursor::NormalCursor));
}

double ClipView::Waveform::ruled_width() const
{
    return zoom_.shows_all() ? 1.0 : zoom_.whole_width();
}

int ClipView::Waveform::line_x(double position) const
{
    const int x = x_of(position);
    return x == getWidth() && zoom_.to() >= 1.0 ? x - 1 : x;
}

void ClipView::Waveform::drag_edge(const juce::MouseEvent& event)
{
    const ClipModel::Target target = owner_.view_.target;
    owner_.done(handles_.drag(owner_.model_, owner_.model_.place_at(target, position_of(event.x)),
                              event.mods.isAltDown()
                                  ? 0
                                  : owner_.model_.snap_step(target, ruled_width())));
}

juce::Rectangle<int> ClipView::Waveform::slice_area(std::size_t n) const
{
    const int from = x_of(cuts_[n]);
    // With a pixel of ground between it and the next.
    return wave_area()
        .withTrimmedTop(transient_height)
        .withX(from)
        .withWidth(std::max(x_of(cuts_[n + 1]) - from - 1, 1));
}

int ClipView::Waveform::x_of(double position) const
{
    return zoom_.x_of(position);
}

void ClipView::Waveform::paint(juce::Graphics& g)
{
    const auto clip = g.getClipBounds();
    if (!offline_.empty()) {
        // Nothing of the file is known (AUD-50): say what is wrong, in the
        // place where the waveform would be.
        g.setColour(parts::to_juce(look::warning));
        g.drawFittedText(juce::String(
                             offline_ + "\nThis clip plays silence until its file is linked."),
                         getLocalBounds().reduced(padding, 4).withTrimmedBottom(getHeight() / 2),
                         juce::Justification::centred, 3);
        return;
    }

    // The ruler, and under it the start, the end and what loops.
    g.setColour(parts::to_juce(look::well));
    g.fillRect(getLocalBounds().removeFromTop(ruler_height));
    g.setFont(parts::font(look::smallest_text));
    for (const ClipModel::RulerMark& mark : ruler_) {
        const int x = line_x(mark.position);
        const int tick = mark.major ? ruler_height : ruler_height / 2;
        g.setColour(parts::to_juce(mark.major ? look::ink : look::muted));
        g.fillRect(x, ruler_height - tick, 1, tick);
        g.drawText(juce::String(mark.label), x + 4, 0, 48, ruler_height - 2,
                   juce::Justification::centredLeft, false);
    }
    handles_.paint(g, handles_area());

    const auto area = wave_area();
    g.setColour(parts::to_juce(look::well));
    g.fillRect(area);
    // Each slice is a block of its own (AUD-61).
    const juce::Colour colour = parts::to_juce(colour_.value_or(look::muted));
    for (std::size_t n = 1; n < cuts_.size(); ++n) {
        const auto block = slice_area(n - 1);
        g.setColour(colour.withAlpha(0.22F));
        g.fillRect(block);
        g.setColour(colour);
        g.drawRect(block, 1);
    }
    const float middle = static_cast<float>(area.getY()) + static_cast<float>(area.getHeight()) / 2.0f;
    const float scale = static_cast<float>(area.getHeight()) / 2.0f - 2.0f;
    const auto& columns = trace_.columns();
    const auto last = std::min(static_cast<int>(columns.size()), clip.getRight());
    g.setColour(colour);
    for (int x = std::max(0, clip.getX()); x < last; ++x) {
        const auto column = reversed_ ? columns.size() - 1 - static_cast<std::size_t>(x)
                                      : static_cast<std::size_t>(x);
        if (column >= trace_.drawn()) {
            continue;
        }
        const float top = middle - std::clamp(columns[column].max, -1.0f, 1.0f) * scale;
        const float bottom = middle - std::clamp(columns[column].min, -1.0f, 1.0f) * scale;
        // At least a pixel high, so silence is a line.
        g.fillRect(static_cast<float>(x), top, 1.0f, std::max(1.0f, bottom - top));
    }

    // What does not play is dimmed.
    const int start = x_of(markers_.start);
    const int end = x_of(markers_.end);
    g.setColour(parts::dim());
    g.fillRect(area.withWidth(std::clamp(start, 0, getWidth())));
    g.fillRect(area.withLeft(std::clamp(end, 0, getWidth())));
    g.setColour(parts::to_juce(look::ink));
    g.fillRect(area.withX(line_x(markers_.start)).withWidth(1));
    g.fillRect(area.withX(markers_.end > 0.0 ? end - 1 : 0).withWidth(1));

    g.setColour(parts::to_juce(look::ink));
    for (const ClipModel::View::Transient& transient : transients_) {
        g.fillRect(line_x(transient.position), area.getY(), 2, transient_height);
    }

    if (owner_.part_) {
        const int from = x_of(std::min(owner_.part_->from, owner_.part_->to));
        const int to = x_of(std::max(owner_.part_->from, owner_.part_->to));
        g.setColour(parts::to_juce(look::ink).withAlpha(0.2F));
        g.fillRect(area.withX(from).withWidth(to - from));
        g.setColour(parts::to_juce(look::ink));
        g.fillRect(area.withX(from).withWidth(1));
        g.fillRect(area.withX(std::max(to - 1, from)).withWidth(1));
    }
    // The place chosen, where no Anchor is.
    if (chosen_) {
        const int x = line_x(*chosen_);
        g.setColour(parts::to_juce(look::ink));
        for (int y = area.getY(); y < area.getBottom(); y += 6) {
            g.fillRect(x, y, 1, 3);
        }
    }
    // Where the audio is pinned to the music (AUD-22); the chosen Anchor is filled.
    const auto top = static_cast<float>(area.getY());
    for (std::size_t n = 0; n < anchors_.size(); ++n) {
        const bool chosen = owner_.chosen_ && owner_.chosen_->anchor == n;
        const int x = line_x(anchors_[n].position);
        g.setColour(parts::to_juce(chosen ? look::ink : look::muted));
        g.fillRect(chosen ? x - 1 : x, area.getY(), chosen ? 3 : 1, area.getHeight());
        const auto middle_x = static_cast<float>(x) + 0.5F;
        juce::Path handle;
        handle.addTriangle(middle_x - 7.0F, top, middle_x + 7.0F, top, middle_x, top + 11.0F);
        g.setColour(parts::to_juce(chosen ? look::ink : look::well));
        g.fillPath(handle);
        g.setColour(parts::to_juce(look::ink));
        g.strokePath(handle, juce::PathStrokeType(1.4F));
    }
    if (playing_x_) {
        g.setColour(parts::to_juce(look::live));
        g.fillRect(*playing_x_ == getWidth() && zoom_.to() >= 1.0 ? *playing_x_ - 1 : *playing_x_,
                   area.getY(), 2, area.getHeight());
    }
    if (!zoom_.shows_all()) {
        g.setColour(parts::to_juce(look::ground));
        g.fillRect(area.withTop(area.getBottom() - sight_height));
        g.setColour(parts::to_juce(look::ink));
        g.fillRect(sight_area());
    }
}

juce::Rectangle<int> ClipView::Waveform::sight_area() const
{
    const int from = juce::roundToInt(zoom_.from() * getWidth());
    return {from, getHeight() - sight_height,
            std::max(4, juce::roundToInt(zoom_.to() * getWidth()) - from), sight_height};
}

std::vector<PaintedPart> ClipView::Waveform::painted_parts() const
{
    if (!offline_.empty()) {
        return {{.role = "text",
                 .name = "Offline",
                 .value = juce::String(offline_),
                 .bounds = getLocalBounds().withTrimmedBottom(getHeight() / 2)}};
    }
    const auto area = wave_area();
    const bool whole = zoom_.shows_all();
    // Empty for one that is out of sight.
    const auto line = [this, area, whole](int x) {
        return area.withX(whole ? std::clamp(x, 0, std::max(0, getWidth() - 1)) : x)
            .withWidth(1)
            .getIntersection(area);
    };
    const auto percent = [](double position) { return juce::String(100.0 * position, 1) + " %"; };
    std::vector<PaintedPart> parts;
    parts.push_back({.role = "wave",
                     .name = "Peaks",
                     .value = juce::String(trace_.drawn()) + " of " + juce::String(trace_.width()),
                     .bounds = area});
    for (const ClipModel::RulerMark& mark : ruler_) {
        parts.push_back({.role = "time",
                         .name = juce::String(mark.label),
                         .value = percent(mark.position),
                         .bounds = {line_x(mark.position), 0, 1, ruler_height}});
    }
    if (playing_x_) {
        parts.push_back({.role = "marker",
                         .name = "Playing",
                         .value = percent(position_of(*playing_x_)),
                         .bounds = line(*playing_x_)});
    }
    parts.push_back({.role = "marker",
                     .name = "Start",
                     .value = percent(markers_.start),
                     .bounds = line(x_of(markers_.start))});
    parts.push_back({.role = "marker",
                     .name = "End",
                     .value = percent(markers_.end),
                     .bounds = line(x_of(markers_.end) - 1)});
    if (loop_) {
        const int from = x_of(markers_.loop_start);
        parts.push_back({.role = "marker",
                         .name = "Loop",
                         .value = percent(markers_.loop_start) + " to " + percent(markers_.loop_end),
                         .bounds = handles_area()
                                       .withTrimmedTop(RegionHandles::height / 2)
                                       .withX(from)
                                       .withWidth(std::max(1, x_of(markers_.loop_end) - from))
                                       .getIntersection(handles_area())});
    }
    handles_.add_parts(parts, handles_area());
    if (!whole) {
        parts.push_back({.role = "scroll",
                         .name = "Part in sight",
                         .value = percent(zoom_.from()) + " to " + percent(zoom_.to()),
                         .bounds = sight_area()});
    }
    if (owner_.part_) {
        const auto [from, to] = std::minmax(owner_.part_->from, owner_.part_->to);
        parts.push_back({.role = "time selection",
                         .name = "Selected part",
                         .value = percent(from) + " to " + percent(to),
                         .bounds = area.withX(x_of(from))
                                       .withWidth(x_of(to) - x_of(from))
                                       .getIntersection(area)});
    }
    for (std::size_t n = 0; n < anchors_.size(); ++n) {
        parts.push_back({.role = "anchor",
                         .name = "Anchor " + juce::String(n + 1),
                         .value = percent(anchors_[n].position),
                         .bounds = line(x_of(anchors_[n].position)),
                         .selected = owner_.chosen_ && owner_.chosen_->anchor == n});
    }
    for (std::size_t n = 1; n < cuts_.size(); ++n) {
        parts.push_back({.role = "slice",
                         .name = "Slice " + juce::String(n),
                         .value = percent(cuts_[n - 1]) + " to " + percent(cuts_[n]),
                         .bounds = slice_area(n - 1).getIntersection(area)});
    }
    for (std::size_t n = 0; n < transients_.size(); ++n) {
        parts.push_back({.role = "transient",
                         .name = "Transient " + juce::String(n + 1),
                         .value = percent(transients_[n].position),
                         .bounds = line(x_of(transients_[n].position)).withHeight(transient_height)});
    }
    return parts;
}

double ClipView::Waveform::snapped(const juce::MouseEvent& event) const
{
    const double position = position_of(event.x);
    return event.mods.isAltDown() || getWidth() <= 0
               ? position
               : owner_.model_.transient_near(owner_.view_.target, position,
                                              snap_reach / zoom_.whole_width());
}

double ClipView::Waveform::position_of(int x) const
{
    return zoom_.place_at(x);
}

// The mark nearest to `x`, if it is near enough to be taken hold of.
template <class Marks>
std::optional<std::size_t> ClipView::Waveform::mark_at(const Marks& marks, int x) const
{
    std::optional<std::size_t> found;
    int nearest = anchor_grab + 1;
    for (std::size_t n = 0; n < marks.size(); ++n) {
        const int distance = std::abs(x_of(marks[n].position) - x);
        if (distance < nearest) {
            nearest = distance;
            found = n;
        }
    }
    return found;
}

std::optional<std::size_t> ClipView::Waveform::anchor_at(int x) const
{
    return mark_at(anchors_, x);
}

std::optional<std::size_t> ClipView::Waveform::transient_at(int x) const
{
    return mark_at(transients_, x);
}

void ClipView::Waveform::mouseDown(const juce::MouseEvent& event)
{
    drag_.reset();
    selects_from_.reset();
    transient_drag_.reset();
    handles_.release();
    const auto at = anchor_at(event.x);
    if (event.mods.isPopupMenu()) {
        owner_.show_wave_menu(position_of(event.x), at, transient_at(event.x));
        return;
    }
    const ClipModel::Target target = owner_.view_.target;
    if (event.mods.isCommandDown() && !event.mods.isShiftDown()) {
        owner_.done(owner_.model_.play_from(target, position_of(event.x)));
        return;
    }
    if (!event.mods.isLeftButtonDown()) {
        return;
    }
    if (handles_.press(owner_.model_, target, event.getPosition(), handles_area(),
                       owner_.model_.place_at(target, position_of(event.x)))) {
        return;
    }
    owner_.select_part(std::nullopt);
    const auto transient = transient_at(event.x);
    if (!at && transient && event.y >= wave_area().getY()
        && event.y < wave_area().getY() + transient_grab_height) {
        transient_drag_ = {.index = *transient, .gesture = Gesture::start(), .target = target};
        owner_.choose_place(transients_[*transient].position);
        return;
    }
    if (!at) {
        selects_from_ = position_of(event.x);
        owner_.choose_place(snapped(event));
        return;
    }
    owner_.choose_anchor(*at);
    Drag drag{.index = *at,
              .move = event.mods.isShiftDown(),
              .gesture = Gesture::start(),
              .target = target,
              .tick = anchors_[*at].tick,
              .frames = owner_.view_.frames};
    // How many ticks the width of the waveform is, around the Anchor, for a
    // drag that moves it.
    const double here = anchors_[*at].position;
    const double a = std::max(0.0, here - 0.05);
    const double b = std::min(1.0, here + 0.05);
    const auto tick_a = owner_.model_.tick_at(target, a);
    const auto tick_b = owner_.model_.tick_at(target, b);
    if (tick_a && tick_b && b > a) {
        drag.ticks_per_width = static_cast<double>(*tick_b - *tick_a) / (b - a);
    }
    drag_ = drag;
}

void ClipView::Waveform::mouseDrag(const juce::MouseEvent& event)
{
    if (handles_.dragging()) {
        if (event.mouseWasDraggedSinceMouseDown()) {
            drag_edge(event);
        }
        return;
    }
    if (transient_drag_) {
        if (event.mouseWasDraggedSinceMouseDown()) {
            owner_.done(owner_.model_.move_transient(transient_drag_->target,
                                                     transient_drag_->index, position_of(event.x),
                                                     transient_drag_->gesture));
        }
        return;
    }
    if (selects_from_) {
        if (event.getDistanceFromDragStart() >= 3) {
            const auto edge = [&](double position) {
                return event.mods.isAltDown()
                           ? position
                           : owner_.model_.beat_near(owner_.view_.target, position,
                                                     ruled_width());
            };
            owner_.select_part(Part{edge(*selects_from_), edge(position_of(event.x))});
        }
        return;
    }
    if (!drag_ || getWidth() <= 0 || event.mods.isPopupMenu()) {
        return;
    }
    std::string message;
    if (drag_->move) {
        const double shift = event.getDistanceFromDragStartX() / zoom_.whole_width();
        auto tick = drag_->tick + static_cast<engine::Tick>(std::llround(shift * drag_->ticks_per_width));
        if (!event.mods.isCtrlDown()) {
            const engine::Tick beat = engine::ticks_per_quarter_note;
            tick = (tick + beat / 2) / beat * beat;
        }
        message = owner_.model_.move_anchor(drag_->target, drag_->index, tick, drag_->gesture);
    } else {
        const double position = snapped(event);
        message = owner_.model_.slide_anchor(
            drag_->target, drag_->index,
            static_cast<std::size_t>(std::llround(position * static_cast<double>(drag_->frames))),
            drag_->gesture);
    }
    if (message != owner_.message_) {
        owner_.done(std::move(message));
    }
}

void ClipView::Waveform::mouseUp(const juce::MouseEvent&)
{
    drag_.reset();
    transient_drag_.reset();
    selects_from_.reset();
    handles_.release();
}

void ClipView::Waveform::mouseDoubleClick(const juce::MouseEvent& event)
{
    if (anchor_at(event.x) || !event.mods.isLeftButtonDown()
        || handles_area().contains(event.getPosition())) {
        return;
    }
    const ClipModel::Target target = owner_.view_.target;
    if (const auto tick = owner_.model_.tick_at(target, position_of(event.x))) {
        owner_.done(owner_.model_.add_anchor(target, *tick));
    }
}

bool ClipView::Waveform::keyPressed(const juce::KeyPress& key)
{
    const auto way = arrow_of(key);
    const auto mods = key.getModifiers();
    const auto& chosen = owner_.chosen_;
    if (mods.isCommandDown() && !mods.isShiftDown() && !mods.isAltDown()) {
        const juce::juce_wchar typed = key.getTextCharacter();
        const bool nearer = typed == '+' || typed == '=' || key.isKeyCode('=') || key.isKeyCode('+');
        if (nearer || typed == '-' || key.isKeyCode('-')) {
            if (chosen) {
                zoomed(zoom_.reveal(chosen->position));
            }
            zoomed(zoom_.zoom_by(nearer ? zoom_per_key : 1.0 / zoom_per_key,
                                 chosen ? x_of(chosen->position) : getWidth() / 2));
            return true;
        }
    }
    if (way && chosen) {
        zoomed(zoom_.reveal(chosen->position));
    }
    const juce::Point<int> here{chosen ? x_of(chosen->position) : 0, wave_area().getCentreY()};
    if (key == juce::KeyPress::escapeKey && owner_.part_) {
        owner_.select_part(std::nullopt);
        return true;
    }
    if (way && way->x != 0 && mods.isShiftDown() && !mods.isCommandDown() && !mods.isAltDown()) {
        key_mouse::keys_went();
        const double from = owner_.part_ ? owner_.part_->from : chosen ? chosen->position : 0.0;
        const double now = owner_.part_ ? owner_.part_->to : from;
        // To the next beat, however near they are, or a hundredth of a clip without beats.
        double to = now;
        for (int n = 1; n <= 200 && to == now; ++n) {
            to = owner_.model_.beat_near(owner_.view_.target,
                                         std::clamp(now + way->x * n / 200.0, 0.0, 1.0));
        }
        owner_.select_part(Part{from, to});
        zoomed(zoom_.reveal(to));
        return true;
    }
    if (way && way->x != 0 && !mods.isCommandDown()) {
        key_mouse::keys_went();
        if (mods.isAltDown()) {
            if (chosen && chosen->anchor) {
                key_mouse::drag(*this, here, here.translated(4 * way->x, 0));
            }
        } else {
            // Far enough to leave an Anchor behind.
            const int far = std::max(getWidth() / 100, anchor_grab + 1);
            const int x = std::clamp(chosen ? here.x + way->x * far : 0, x_of(0.0),
                                     std::max(x_of(0.0), x_of(1.0) - 1));
            if (const auto anchor = anchor_at(x)) {
                owner_.choose_anchor(*anchor);
            } else {
                owner_.choose_place(position_of(x));
            }
            zoomed(zoom_.reveal(owner_.chosen_->position));
        }
        if (auto* const handler = getAccessibilityHandler()) {
            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        }
        return true;
    }
    if (!chosen) {
        return false;
    }
    if (key == juce::KeyPress::returnKey) {
        owner_.done(owner_.model_.play_from(owner_.view_.target, chosen->position));
        return true;
    }
    if (is_menu_key(key)) {
        key_mouse::open_menu(*this, here);
        return true;
    }
    return false;
}

std::optional<juce::Rectangle<int>> ClipView::Waveform::focus_within() const
{
    if (!owner_.chosen_) {
        return std::nullopt;
    }
    return wave_area()
        .withX(x_of(owner_.chosen_->position) - 2)
        .withWidth(5)
        .getIntersection(getLocalBounds());
}

std::unique_ptr<juce::AccessibilityHandler> ClipView::Waveform::createAccessibilityHandler()
{
    return handler_for_parts(*this, [this]() -> juce::String {
        const auto& chosen = owner_.chosen_;
        if (!chosen) {
            return {};
        }
        return (chosen->anchor ? "Anchor " + juce::String(*chosen->anchor + 1) + " at "
                               : juce::String("Place "))
               + juce::String(100.0 * chosen->position, 1) + " %";
    });
}

// ---- The view ----------------------------------------------------------------

ClipView::ClipView(ClipModel& model, NoteEditorModel& notes, ClipCurvesModel& curves,
                   ModulationModel& modulation)
    : model_(model),
      notes_(notes),
      curves_model_(curves),
      groove_(model.grooves()),
      groove_timing_("Timing", percent(engine::GrooveUse::least_amount,
                                       engine::GrooveUse::most_amount, 100)),
      groove_first_("Quantize first", percent(0, 100, 0)),
      groove_random_("Random", percent(0, 100, 0)),
      waveform_(*this),
      editor_(notes, model),
      curves_(curves, [this] { return scale(); }),
      tabs_(notes, modulation)
{
    tabs_.on_page = [this] {
        refresh();
        resized();
        repaint();
    };
    tabs_.on_result = [this](const NoteEditorModel::Result& result) { editor_.show(result); };
    addChildComponent(tabs_);
    const auto position = [this](ClipModel::Field field) {
        return [this, field](const ClipModel::Target& target, const std::string& text) {
            return model_.set_position(target, field, text);
        };
    };
    add_field(name_, "Name", "The clip's name; the file keeps its own",
              [this](const ClipModel::Target& target, const std::string& text) {
                  return model_.set_name(target, text);
              });
    add_field(start_, "Start", "Where the clip starts playing",
              position(ClipModel::Field::start));
    add_field(end_, "End", "Where the clip stops playing", position(ClipModel::Field::end));
    add_field(loop_start_, "Loop start", "Where the loop starts",
              position(ClipModel::Field::loop_start));
    add_field(loop_length_, "Loop length", "How long the loop is",
              position(ClipModel::Field::loop_length));

    add_field(tempo_, "Source tempo", tempo_tip,
              [this](const ClipModel::Target& target, const std::string& text) {
                  return model_.set_source_tempo(target, text);
              });
    add_button(halve_, "Halve the source tempo, for one read an octave too fast");
    halve_.onClick = [this] { done(model_.halve_source_tempo(view_.target)); };
    add_button(double_, "Double the source tempo, for one read an octave too slow");
    double_.onClick = [this] { done(model_.double_source_tempo(view_.target)); };
    add_button(fit_, "Replace the Anchors with one at the start and one a number of bars later");
    fit_.onClick = [this] { show_fits(); };

    add_button(add_anchor_, "Pins the audio at the place chosen, so that nothing is heard to change");
    add_anchor_.onClick = [this] {
        if (chosen_) {
            done(model_.add_anchor(view_.target, chosen_->tick));
        }
    };
    add_button(downbeat_, "Makes the place chosen the clip's start; what is before it goes");
    downbeat_.onClick = [this] {
        if (chosen_) {
            const engine::Tick tick = chosen_->tick;
            chosen_.reset(); // the first Anchor, which will be there
            done(model_.set_downbeat(view_.target, tick));
        }
    };
    add_button(delete_anchor_, "Takes the Anchor chosen away; a clip keeps at least one");
    delete_anchor_.onClick = [this] {
        if (chosen_ && chosen_->anchor) {
            done(model_.delete_anchor(view_.target, *chosen_->anchor));
        }
    };

    halve_.setTitle("Halve the tempo");
    double_.setTitle("Double the tempo");
    waveform_.setTitle("Waveform");
    waveform_.setTooltip("Ctrl-click to play from there");
    editor_.setTitle("Notes");
    colour_.setTooltip("The clip's colour");
    keep_focus_away(colour_);
    colour_.setTitle("Colour");
    colour_.onClick = [this] { show_colours(); };
    juce::StringArray signatures{"Project's"};
    for (const engine::TimeSignature& signature : time_signature_choices()) {
        signatures.add(juce::String(time_signature_name(signature)));
    }
    add_list(signature_, "Time signature", "The clip's time signature, for display", signatures,
             [this](const ClipModel::Target& target, std::size_t item) {
                 return model_.set_time_signature(
                     target, item == 0 ? std::nullopt
                                       : std::optional(time_signature_choices().at(item - 1)));
             });
    using Edge = ClipModel::Edge;
    add_field(place_, "Position", "Where on the Timeline the clip starts",
              [this](const ClipModel::Target& target, const std::string& text) {
                  return model_.set_place(target, text);
              });
    add_field(length_, "Length", "How long the clip is on the Timeline",
              [this](const ClipModel::Target& target, const std::string& text) {
                  return model_.set_length(target, text);
              });
    for (const auto& [field, curve, edge, name] :
         {std::tuple{&fade_in_, &curve_in_, Edge::start, "Fade in"},
          std::tuple{&fade_out_, &curve_out_, Edge::end, "Fade out"}}) {
        add_field(*field, name, "How long the clip fades; 0 for not at all",
                  [this, edge](const ClipModel::Target& target, const std::string& text) {
                      return model_.set_fade(target, edge, text);
                  });
        add_field(*curve, juce::String(name) + " curve",
                  "How the fade bends, from -100 % to +100 %; 0 is straight",
                  [this, edge](const ClipModel::Target& target, const std::string& text) {
                      return model_.set_fade_curve(target, edge, text);
                  });
        field->row.keep(curve_width + 4);
    }
    add_field(crossfade_, "Crossfade",
              "Over how long the clip gives way to the one that begins where it ends; 0 for not "
              "at all",
              [this](const ClipModel::Target& target, const std::string& text) {
                  return model_.set_crossfade(target, text);
              });
    add_list(shape_, "Crossfade shape",
             "Equal power for two sounds that differ, Equal gain for two parts of one",
             {"Equal power", "Equal gain"},
             [this](const ClipModel::Target& target, std::size_t item) {
                 return model_.set_crossfade_shape(target,
                                                   item == 0 ? engine::Crossfade::Shape::equal_power
                                                             : engine::Crossfade::Shape::equal_gain);
             });
    juce::StringArray launch_modes;
    for (const engine::LaunchMode mode : launch_mode_choices) {
        launch_modes.add(juce::String(launch_mode_name(mode)));
    }
    add_list(launch_mode_, "Launch mode",
             "What pressing and releasing the clip's launch control does", launch_modes,
             [this](const ClipModel::Target& target, std::size_t item) {
                 return model_.set_launch_mode(target, launch_mode_choices.at(item));
             });
    juce::StringArray quantizations{"Global"};
    for (const engine::LaunchQuantization choice : launch_quantization_choices()) {
        quantizations.add(juce::String(launch_quantization_name(choice)));
    }
    add_list(quantization_, "Launch quantization", "When a launch of this clip takes effect",
             quantizations, [this](const ClipModel::Target& target, std::size_t item) {
                 return model_.set_launch_quantization(
                     target, item == 0 ? std::nullopt
                                       : std::optional(launch_quantization_choices().at(item - 1)));
             });
    add_field(velocity_, "Velocity to volume",
              "How much softer the clip plays when its pad is hit softly, from 0 to 100 %",
              [this](const ClipModel::Target& target, const std::string& typed) {
                  return model_.set_velocity_to_volume(target, typed);
              });
    quantization_row_.keep(velocity_width + 4);
    juce::StringArray stretch_modes;
    for (const auto& mode : engine::stretch_mode_words) {
        stretch_modes.add(juce::String(stretch_mode_name(mode.value)));
    }
    add_list(mode_, "Stretch mode", "How the clip is stretched to the tempo",
             stretch_modes,
             [this](const ClipModel::Target& target, std::size_t item) {
                 return model_.set_stretch_mode(target, engine::stretch_mode_words.at(item).value);
             });
    using Use = engine::GrooveUse;
    groove_.setTitle("Groove");
    groove_.setTooltip("What moves the slices as they play; the file stays as it is");
    keep_focus_away(groove_);
    addChildComponent(groove_);
    groove_.its = [this] { return model_.its_groove(); };
    groove_.on_groove = [this](const std::optional<engine::Groove>& groove) {
        done(model_.set_groove(view_.target, groove));
    };
    for (const auto& [cell, title, tooltip, amount] :
         std::initializer_list<std::tuple<ControlCell*, const char*, const char*, int Use::*>>{
             {&groove_timing_, "Groove timing",
              "How much of its timing is heard; below 0 the other way", &Use::timing},
             {&groove_first_, "Quantize first",
              "How much of the way to the groove's steps slices go first", &Use::quantize},
             {&groove_random_, "Groove random", "How much is left to chance", &Use::random}}) {
        add_cell(*cell, title, tooltip,
                 [this, amount](const ClipModel::Target& target, double value, Gesture gesture) {
                     std::optional<Use> use = view_.groove;
                     if (!use) {
                         return std::string();
                     }
                     (*use).*amount = juce::roundToInt(value);
                     return model_.change_groove(target, *use, gesture);
                 });
    }
    add_button(write_groove_, "Put Anchors where the slices are heard, and take the groove away");
    write_groove_.onClick = [this] { done(model_.write_groove(view_.target)); };
    add_button(take_groove_,
               "Save how far this clip's transients are off a grid as a groove, for any clip");
    take_groove_.onClick = [this] { ask_groove_grid(); };
    juce::StringArray cuts;
    for (const auto& cut : engine::cut_at_words) {
        cuts.add(cut.value == engine::CutAt::transients ? "Transients" : std::string(cut.word));
    }
    add_list(cut_at_, "Cut at", "Where the clip is cut into slices", cuts,
             [this](const ClipModel::Target& target, std::size_t item) {
                 return model_.set_cut_at(target, engine::cut_at_words.at(item).value);
             });
    add_field(slice_length_, "Slice length",
              "How much of its time each slice sounds, from 1 to 100 %",
              [this](const ClipModel::Target& target, const std::string& typed) {
                  return model_.set_slice_length(target, typed);
              });
    fill_.setTitle("Fill");
    add_button(fill_, "Where a slice is over before the next, its end goes back and forth, "
                      "fading; off, it is silent");
    fill_.onClick = [this] { done(model_.set_slice_fill(view_.target, fill_.getToggleState())); };
    add_button(legato_, "Starts as far in as the clip it replaces is");
    legato_.onClick = [this] { done(model_.set_legato(view_.target, legato_.getToggleState())); };

    add_button(active_, "An inactive clip does not play when launched");
    active_.onClick = [this] { done(model_.set_active(view_.target, active_.getToggleState())); };
    add_button(loop_, "Plays the loop over and over; needs Stretch");
    loop_.onClick = [this] { done(model_.set_loop(view_.target, loop_.getToggleState())); };
    stretch_.setTitle("Stretch");
    add_button(stretch_, "Follows the tempo; off, the file plays at its own speed");
    stretch_.onClick = [this] { done(model_.set_stretch(view_.target, stretch_.getToggleState())); };
    add_button(declick_, "Short fades where the clip is cut");
    declick_.onClick = [this] { done(model_.set_declick(view_.target, declick_.getToggleState())); };
    add_button(reversed_, "Plays the clip backwards; its file stays as it is");
    reversed_.onClick = [this] {
        done(model_.set_reversed(view_.target, reversed_.getToggleState()));
    };

    add_cell(gain_, "Gain", "The clip's gain", [this](const ClipModel::Target& target, double value, Gesture gesture) {
        return model_.set_gain_db(target, ClipModel::gain_from_control(value), gesture);
    });
    transpose_.slider().setRange(transpose_.slider().getMinimum(),
                                 transpose_.slider().getMaximum(), 1.0);
    add_cell(transpose_, "Transpose",
             "Moves the pitch in semitones, keeping the timing; needs Smooth or Slices",
             [this](const ClipModel::Target& target, double value, Gesture gesture) {
                 return model_.set_transpose(target, static_cast<int>(std::lround(value)),
                                             gesture);
             });
    add_cell(detune_, "Detune", "Moves the pitch in cents, keeping the timing; needs Smooth or Slices",
             [this](const ClipModel::Target& target, double value, Gesture gesture) {
                 return model_.set_detune_cents(target, value, gesture);
             });
    formants_.setTitle("Keep formants");
    add_button(formants_, "Keeps the timbre of a voice where it was when the pitch moves");
    formants_.onClick = [this] {
        done(model_.set_preserve_formants(view_.target, formants_.getToggleState()));
    };
    add_cell(sensitivity_, "Sensitivity", "How weak a transient may be to count: with more, more do",
             [this](const ClipModel::Target& target, double value, Gesture gesture) {
                 return model_.set_transient_sensitivity(target, value / 100.0, gesture);
             });
    sensitivity_.set_in_a_row(true);
    add_button(anchors_on_all_, "Sets an Anchor on each transient, in the part selected or the whole "
                                "clip; nothing is heard to change");
    anchors_on_all_.onClick = [this] {
        done(model_.set_anchors_on_transients(view_.target, part_or_all()));
    };
    add_button(quantize_, "Moves the transients to the grid, in the part selected or the whole clip");
    quantize_.onClick = [this] { quantize(); };
    quantize_step_.setTitle("Quantize to");
    quantize_step_.setTooltip("The steps of the grid that the transients move to");
    juce::StringArray steps;
    for (const ClipModel::QuantizeStep& step : ClipModel::quantize_steps()) {
        steps.add(step.name);
    }
    (void)quantize_step_.offer(steps, 1);
    quantize_step_.setSelectedId(static_cast<int>(ClipModel::usual_quantize_step) + 1,
                                 juce::dontSendNotification);
    addChildComponent(quantize_step_);
    quantize_strength_.setTitle("Quantize strength");
    quantize_strength_.setTooltip("How far the transients move towards the grid, in percent");
    quantize_strength_.setEditable(true, true, false);
    quantize_strength_.setColour(juce::Label::backgroundColourId, parts::to_juce(look::well));
    const auto show_strength = [this] {
        quantize_strength_.setText(juce::String(juce::roundToInt(100.0 * strength_)) + " %",
                                   juce::dontSendNotification);
    };
    quantize_strength_.onTextChange = [this, show_strength] {
        const juce::String typed = quantize_strength_.getText().trim();
        if (typed.isNotEmpty() && juce::CharacterFunctions::isDigit(typed[0])) {
            strength_ = std::clamp(typed.getDoubleValue() / 100.0, 0.0, 1.0);
        }
        show_strength();
    };
    show_strength();
    addChildComponent(quantize_strength_);
    addChildComponent(waveform_);
    add_button(link_file_, "Choose the file for this clip's missing file; every clip that names it follows");
    link_file_.onClick = [this] {
        if (on_link_file && view_.offline) {
            on_link_file(engine::path_from_utf8(view_.file));
        }
    };
    add_button(search_folder_, "Search a folder and its subfolders for every missing file");
    search_folder_.onClick = [this] {
        if (on_search_folder) {
            on_search_folder();
        }
    };
    editor_.on_message = [this](std::string message) {
        if (message != message_) {
            done(std::move(message));
        }
    };
    next_action_.set_narrow(true);
    for (juce::Component* const row : std::initializer_list<juce::Component*>{
             &colour_row_, &signature_row_, &launch_mode_row_, &quantization_row_, &shape_row_,
             &cut_at_row_}) {
        addChildComponent(row);
    }
    addChildComponent(next_action_);
    legato_.toFront(false); // it is in the first row of the Next Action's
    addChildComponent(editor_);
    curves_.on_message = [this](std::string message) {
        if (message != message_) {
            done(std::move(message));
        }
    };
    curves_.on_layout = [this] { resized(); };
    addChildComponent(curves_);

    refresh();
    startTimerHz(refreshes_per_second);
    set_refresh_ms(*this, 1000 / refreshes_per_second);
}

ClipView::~ClipView()
{
    stopTimer();
}

void ClipView::add_field(
    TextField& field, const juce::String& title, const juce::String& tooltip,
    std::function<std::string(const ClipModel::Target&, const std::string&)> set)
{
    field.text.setTitle(title);
    field.text.setTooltip(tooltip);
    // Click to type; Return or a click elsewhere keeps what was typed, Escape
    // does not.
    field.text.setEditable(true, true, false);
    field.text.setColour(juce::Label::backgroundColourId, parts::to_juce(look::well));
    field.text.onEditorShow = [this, &field] { field.target = view_.target; };
    field.text.onTextChange = [this, &field, set = std::move(set)] {
        done(set(field.target, field.text.getText().trim().toStdString()));
    };
    addChildComponent(field.row);
}

void ClipView::add_list(ChoiceBox& list, const juce::String& title, const juce::String& tooltip,
                        const juce::StringArray& items,
                        std::function<std::string(const ClipModel::Target&, std::size_t)> choose)
{
    list.setTitle(title);
    list.setTooltip(tooltip);
    (void)list.offer(items, 1);
    // What is chosen is for the clip that was shown as the list opened.
    const auto opened_on = std::make_shared<ClipModel::Target>();
    list.on_open = [this, opened_on] { *opened_on = view_.target; };
    list.on_choice = [this, &list, opened_on, choose = std::move(choose)] {
        if (list.getSelectedId() > 0) {
            done(choose(*opened_on, static_cast<std::size_t>(list.getSelectedId() - 1)));
        }
    };
    if (list.getParentComponent() == nullptr) {
        addChildComponent(list);
    }
}

void ClipView::add_cell(ControlCell& cell, const juce::String& title, const juce::String& tooltip,
                        std::function<std::string(const ClipModel::Target&, double, Gesture)> set)
{
    cell.slider().setTitle(title);
    cell.slider().setTooltip(tooltip + "; double-click for the default");
    // A drag is for the clip that it began on.
    const auto dragged = std::make_shared<ClipModel::Target>();
    cell.slider().onDragStart = [this, dragged] { *dragged = view_.target; };
    cell.on_change = [this, &cell, dragged, set = std::move(set)] {
        const bool drag = cell.slider().isMouseButtonDown();
        std::string message = set(drag ? *dragged : view_.target, cell.slider().getValue(),
                                  drag ? cell.slider().gesture() : Gesture{});
        if (message != message_) {
            done(std::move(message));
        }
    };
    addChildComponent(cell);
}

void ClipView::ask_groove_grid()
{
    juce::PopupMenu menu;
    menu.addSectionHeader("Against the grid");
    const auto steps = ClipModel::quantize_steps();
    for (std::size_t n = 0; n < steps.size(); ++n) {
        menu.addItem(steps[n].name, [safe = juce::Component::SafePointer(this), n,
                                     target = view_.target] {
            if (safe != nullptr) {
                safe->done(safe->model_.take_groove(target, n));
            }
        });
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(take_groove_));
}

void ClipView::add_button(juce::Button& button, const juce::String& tooltip)
{
    button.setTooltip(tooltip);
    keep_focus_away(button);
    addChildComponent(button);
}

void ClipView::show_text(TextField& field, const std::string& text)
{
    if (!field.text.isBeingEdited()) {
        field.text.setText(juce::String(text), juce::dontSendNotification);
    }
}

void ClipView::done(std::string message)
{
    message_ = std::move(message);
    refresh();
    repaint();
}

void ClipView::timerCallback()
{
    refresh();
}

void ClipView::refresh()
{
    ClipModel::View view = model_.view();
    const bool other = view.shown != view_.shown || view.target != view_.target;
    if (other) {
        message_.clear(); // what was said was about another clip
    }
    const auto sliced_in = [](const ClipModel::View& of) {
        return of.stretch_mode == engine::StretchMode::slices;
    };
    const bool layout = other || view.midi != view_.midi || sliced_in(view) != sliced_in(view_)
                        || view.on_timeline.has_value() != view_.on_timeline.has_value();
    if (view.tempo_from != view_.tempo_from) {
        // There too, as there is not always room to write it.
        tempo_.text.setTooltip(view.tempo_from.empty()
                                   ? juce::String(tempo_tip)
                                   : juce::String(view.tempo_from) + ". " + tempo_tip);
        repaint();
    }
    view_ = std::move(view);

    const bool shown = view_.shown;
    const bool audio = shown && !view_.midi;
    const bool offline = audio && view_.offline;
    // Of a MIDI clip another page may be in its place (UI-161).
    const bool own_page = shows_own_page();
    tabs_.setVisible(shown && view_.midi);
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &name_.row, &colour_row_, &signature_row_, &active_, &start_.row, &end_.row, &loop_,
             &loop_start_.row, &loop_length_.row}) {
        component->setVisible(own_page);
    }
    const bool placed = shown && view_.on_timeline.has_value();
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &launch_mode_row_, &quantization_row_, &velocity_.row, &legato_,
             &next_action_}) {
        component->setVisible(own_page && !placed);
    }
    for (juce::Component* component :
         std::initializer_list<juce::Component*>{&place_.row, &length_.row}) {
        component->setVisible(own_page && placed);
    }
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &fade_in_.row, &curve_in_.row, &fade_out_.row, &curve_out_.row, &crossfade_.row,
             &shape_row_}) {
        component->setVisible(placed && audio);
    }
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &declick_, &reversed_, &stretch_, &mode_, &tempo_.row, &halve_, &double_, &fit_,
             &transpose_, &detune_, &gain_, &waveform_}) {
        component->setVisible(audio);
    }
    const bool sliced = audio && sliced_in(view_);
    for (juce::Component* component :
         std::initializer_list<juce::Component*>{&cut_at_row_, &slice_length_.row, &fill_, &groove_,
                                                 &groove_timing_, &groove_first_, &groove_random_,
                                                 &write_groove_}) {
        component->setVisible(sliced);
    }
    formants_.setVisible(audio && !sliced);
    for (juce::Component* component :
         std::initializer_list<juce::Component*>{&add_anchor_, &downbeat_, &delete_anchor_,
                                                 &sensitivity_, &anchors_on_all_, &quantize_,
                                                 &quantize_step_, &quantize_strength_, &take_groove_}) {
        component->setVisible(audio && !offline);
    }
    editor_.setVisible(shown && view_.midi);
    link_file_.setVisible(offline);
    search_folder_.setVisible(offline);
    if (layout) {
        chosen_.reset();
        resized();
        repaint();
    }
    head_.show(shown ? juce::String(view_.name) : juce::String("No clip is selected"),
               !shown ? "" : placed ? "on the Timeline" : view_.midi ? "MIDI clip" : "Audio clip", view_.seen_colour);
    curves_.setVisible(shown && !offline);
    curves_.refresh();
    if (!shown) {
        return;
    }
    if (part_ && !(part_of_ == view_.target)) {
        select_part(std::nullopt); // another clip
    }
    if (view_.midi) {
        editor_.refresh();
        tabs_.refresh();
    }

    show_text(name_, view_.name);
    show_text(start_, view_.start);
    show_text(end_, view_.end);
    show_text(loop_start_, view_.loop_start);
    show_text(loop_length_, view_.loop_length);
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &loop_, &loop_start_.text, &loop_length_.text}) {
        component->setEnabled(view_.can_loop);
    }
    if (const auto& there = view_.on_timeline) {
        show_text(place_, there->position);
        show_text(length_, there->length);
        show_text(fade_in_, there->fade_in);
        show_text(fade_out_, there->fade_out);
        show_text(curve_in_, ClipModel::curve_text(there->curve_in));
        show_text(curve_out_, ClipModel::curve_text(there->curve_out));
        show_text(crossfade_, there->crossfade);
        crossfade_.text.setEnabled(there->can_crossfade);
        shape_.setEnabled(there->shape.has_value());
        shape_.show_text(there->shape == engine::Crossfade::Shape::equal_gain ? "Equal gain"
                                                                              : "Equal power");
    }
    active_.setToggleState(view_.active, juce::dontSendNotification);
    loop_.setToggleState(view_.loop, juce::dontSendNotification);
    show_colour();
    signature_.show_text(view_.time_signature ? juce::String(time_signature_name(*view_.time_signature))
                                              : juce::String("Project's"));
    launch_mode_.show_text(juce::String(launch_mode_name(view_.launch_mode)));
    legato_.setToggleState(view_.legato, juce::dontSendNotification);
    show_text(velocity_, std::to_string(std::lround(100.0 * view_.velocity_to_volume)) + " %");
    next_action_.show(view_.next_action, view_.signature, 1, model_.next_choices(),
                      [this, target = view_.target](const engine::NextAction& action,
                                                    Gesture gesture) {
                          done(model_.set_next_action(target, action, gesture));
                      });
    quantization_.show_text(
        view_.launch_quantization ? juce::String(launch_quantization_name(*view_.launch_quantization))
                                  : juce::String("Global"));
    if (audio) {
        stretch_.setToggleState(view_.stretch, juce::dontSendNotification);
        mode_.show_text(juce::String(stretch_mode_name(view_.stretch_mode)));
        mode_.setEnabled(view_.stretch);
        cut_at_.show_text(cut_at_.getItemText(static_cast<int>(view_.slices.cut_at)));
        show_text(slice_length_, std::to_string(std::lround(100.0 * view_.slices.length)) + " %");
        fill_.setToggleState(view_.slices.fill, juce::dontSendNotification);
        for (juce::Component* component :
             std::initializer_list<juce::Component*>{&cut_at_, &slice_length_.text, &fill_, &groove_}) {
            component->setEnabled(view_.stretch);
        }
        groove_.show(view_.groove_name);
        const engine::GrooveUse use = view_.groove.value_or(engine::GrooveUse{});
        for (const auto& [cell, value] : {std::pair{&groove_timing_, use.timing},
                                          {&groove_first_, use.quantize},
                                          {&groove_random_, use.random}}) {
            cell->setEnabled(view_.stretch && view_.groove.has_value());
            cell->follow(value);
        }
        write_groove_.setEnabled(view_.stretch && view_.groove.has_value() && !offline);
        take_groove_.setEnabled(!view_.transients.empty());
        declick_.setToggleState(view_.declick, juce::dontSendNotification);
        reversed_.setToggleState(view_.reversed, juce::dontSendNotification);
        gain_.follow(ClipModel::control_from_gain(view_.gain_db));
        // Pitch moves only in some modes, with Stretch on (AUD-30).
        for (juce::Component* component : std::initializer_list<juce::Component*>{
                 &transpose_, &detune_, &formants_}) {
            component->setEnabled(view_.can_transpose);
        }
        transpose_.follow(view_.transpose);
        detune_.follow(view_.detune_cents);
        formants_.setToggleState(view_.preserve_formants, juce::dontSendNotification);
        sensitivity_.follow(100.0 * view_.transient_sensitivity);
        follow_chosen();
        waveform_.show(view_);
        show_text(tempo_, view_.source_tempo);
        for (juce::Component* component : std::initializer_list<juce::Component*>{
                 &tempo_.text, &halve_, &double_, &fit_, &anchors_on_all_, &quantize_}) {
            component->setEnabled(!view_.anchors.empty());
        }
    }
}

std::optional<ClipCurves::Scale> ClipView::scale()
{
    if (!view_.shown) {
        return std::nullopt;
    }
    if (view_.midi) {
        const double first = static_cast<double>(notes_.tick_at(0));
        const double each = std::max(notes_.ticks_per_pixel(), 1.0e-6);
        return ClipCurves::Scale{
            .x_of = [first, each](double tick) { return (tick - first) / each; },
            .tick_at = [first, each](double x) { return first + x * each; },
            .step = notes_.grid_step(),
            .snaps = notes_.snap(),
            .go_along =
                [this](int by) {
                    if (notes_.scroll_by(by, 0)) {
                        editor_.repaint();
                        curves_.refresh();
                    }
                }};
    }
    const auto waveform = curves_model_.waveform(view_.target);
    if (!waveform) {
        return std::nullopt;
    }
    const double width = std::max(1.0, waveform_.zoom().whole_width());
    const double from = waveform_.zoom().from();
    return ClipCurves::Scale{
        .x_of = [map = *waveform, width,
                 from](double tick) { return (map.position_of(tick) - from) * width; },
        .tick_at = [map = *waveform, width,
                    from](double x) { return map.tick_at(from + x / width); },
        .step = {},
        .snaps = true,
        .go_along = [this](int by) { waveform_.scroll_by(by); }};
}

bool ClipView::can_crop() const
{
    return isShowing() && (view_.midi ? editor_.can_crop() : part_.has_value());
}

void ClipView::crop()
{
    if (view_.midi) {
        editor_.crop();
    } else if (part_) {
        std::string refused = model_.crop(part_of_, part_->from, part_->to);
        if (refused.empty()) {
            select_part(std::nullopt);
        }
        done(std::move(refused));
    }
}

void ClipView::select_part(std::optional<Part> part)
{
    if (part && part->from == part->to) {
        part.reset();
    }
    if (part != part_) {
        part_ = part;
        part_of_ = view_.target;
        waveform_.repaint();
    }
}

void ClipView::choose_place(double position)
{
    const auto tick = model_.tick_at(view_.target, position);
    if (!tick) {
        return; // there are no Anchors
    }
    chosen_ = Chosen{.position = position, .tick = *tick,
                     .anchor = std::nullopt, .anchors = view_.anchors.size()};
    refresh();
}

void ClipView::choose_anchor(std::size_t anchor)
{
    const auto& at = view_.anchors.at(anchor);
    chosen_ = Chosen{.position = at.position,
                     .tick = at.tick,
                     .anchor = anchor,
                     .anchors = view_.anchors.size()};
    refresh();
}

void ClipView::follow_chosen()
{
    const auto& anchors = view_.anchors;
    const std::optional<Chosen> before = chosen_;
    if (anchors.empty()) {
        chosen_.reset();
    } else if (!chosen_) {
        chosen_.emplace().anchor = 0;
    } else if (chosen_->anchors != anchors.size()) {
        // One came or went: whichever is at the place now, if any.
        const double frame = chosen_->position * static_cast<double>(view_.frames);
        const auto at = std::ranges::find_if(anchors, [frame](const auto& anchor) {
            return std::abs(static_cast<double>(anchor.sample) - frame) <= 2.0;
        });
        chosen_->anchor = at != anchors.end()
                              ? std::optional(static_cast<std::size_t>(at - anchors.begin()))
                              : std::nullopt;
    }
    if (chosen_) {
        chosen_->anchors = anchors.size();
        if (chosen_->anchor) {
            chosen_->position = anchors[*chosen_->anchor].position;
            chosen_->tick = anchors[*chosen_->anchor].tick;
        } else {
            chosen_->tick = model_.tick_at(view_.target, chosen_->position).value_or(chosen_->tick);
        }
    }
    add_anchor_.setEnabled(chosen_ && !chosen_->anchor);
    downbeat_.setEnabled(chosen_.has_value());
    delete_anchor_.setEnabled(chosen_ && chosen_->anchor && anchors.size() > 1);
    const bool moved = before.has_value() != chosen_.has_value()
                       || (chosen_ && (before->tick != chosen_->tick
                                       || before->anchor != chosen_->anchor
                                       || before->anchors != chosen_->anchors));
    if (moved) {
        repaint();
        waveform_.repaint();
    }
}

juce::String ClipView::chosen_text() const
{
    if (!chosen_) {
        return "No Anchors: Stretch is off";
    }
    const juce::String at(model_.position_text(view_.target, chosen_->tick));
    return chosen_->anchor ? "Anchor " + juce::String(*chosen_->anchor + 1) + " of "
                                 + juce::String(view_.anchors.size()) + ", at " + at
                           : "No Anchor at " + at;
}

void ClipView::show_colour()
{
    juce::String name = "Track's";
    juce::Colour back = getLookAndFeel().findColour(juce::TextButton::buttonColourId);
    juce::Colour text = getLookAndFeel().findColour(juce::TextButton::textColourOffId);
    if (view_.colour) {
        const auto named = std::ranges::find(colour_choices(), *view_.colour, &NamedColour::colour);
        name = named != colour_choices().end() ? juce::String(named->name) : juce::String("Its own");
        back = parts::to_juce(*view_.colour);
        text = parts::to_juce(look::text_on(*view_.colour));
    }
    colour_.setButtonText(name);
    colour_.setColour(juce::TextButton::buttonColourId, back);
    colour_.setColour(juce::TextButton::textColourOffId, text);
}

bool ClipView::shows_own_page() const
{
    return view_.shown && (!view_.midi || tabs_.page() == NoteTabs::Page::clip);
}

void ClipView::resized()
{
    auto area = getLocalBounds().reduced(margin, margin - 2);
    const bool midi = view_.shown && view_.midi;
    auto settings = area.removeFromLeft(settings_width(view_)).reduced(padding, 6);
    area.removeFromLeft(gap);
    if (midi) {
        // Its own page has the tabs over it, and shows through under them.
        tabs_.setBounds(shows_own_page() ? settings.withHeight(NoteTabs::tabs_height) : settings);
        settings.removeFromTop(NoteTabs::tabs_height);
    }
    const int heading_height = midi ? narrow_heading : usual_heading;

    const auto next_column = [&settings, heading_height](int width) {
        const auto column = settings.removeFromLeft(width);
        settings.removeFromLeft(column_gap);
        return column.withTrimmedTop(heading_height);
    };
    const auto stack = [](juce::Rectangle<int>& column,
                          std::initializer_list<juce::Component*> rows, int height = row_height) {
        for (juce::Component* const row : rows) {
            row->setBounds(column.removeFromTop(height));
        }
    };
    auto column = next_column(clip_width);
    stack(column, {&name_.row, &colour_row_, &signature_row_, &active_, &declick_, &reversed_});
    column = next_column(plays_width);
    stack(column, {&start_.row, &end_.row, &loop_, &loop_start_.row, &loop_length_.row});
    if (!midi) {
        const auto whole = settings.withWidth(stretch_width);
        stretch_.setBounds(whole.withHeight(heading_height).removeFromRight(30));
        column = next_column(stretch_width);
        mode_.setBounds(column.removeFromTop(row_height).reduced(0, 1));
        auto row = column.removeFromTop(row_height);
        double_.setBounds(row.removeFromRight(30).reduced(0, 1));
        row.removeFromRight(4);
        halve_.setBounds(row.removeFromRight(30).reduced(0, 1));
        row.removeFromRight(4);
        tempo_.row.setBounds(row);
        row = column.removeFromTop(row_height);
        fit_.setBounds(row.removeFromLeft(80).reduced(0, 1));
        row.removeFromLeft(gap);
        formants_.setBounds(row);
        if (view_.stretch_mode == engine::StretchMode::slices) {
            cut_at_row_.setBounds(column.removeFromTop(row_height));
            row = column.removeFromTop(row_height);
            fill_.setBounds(row.removeFromRight(70).reduced(0, 1));
            row.removeFromRight(gap);
            slice_length_.row.setBounds(row);
        }
        stack(column, {&transpose_, &detune_, &gain_}, cell_height);
        if (view_.stretch_mode == engine::StretchMode::slices) {
            column = next_column(groove_width);
            groove_.setBounds(column.removeFromTop(row_height).reduced(0, 1));
            stack(column, {&groove_timing_, &groove_first_, &groove_random_}, cell_height);
            write_groove_.setBounds(column.removeFromTop(row_height).reduced(0, 1));
            take_groove_.setBounds(column.removeFromTop(row_height).reduced(0, 1));
        }
    }
    column = next_column(launch_width);
    if (view_.on_timeline) {
        stack(column, {&place_.row, &length_.row, &fade_in_.row, &fade_out_.row, &crossfade_.row,
                       &shape_row_});
        for (const auto& [curve, fade] :
             {std::pair{&curve_in_, &fade_in_}, {&curve_out_, &fade_out_}}) {
            curve->row.setBounds(fade->row.getBounds().removeFromRight(curve_width));
        }
        curve_in_.row.toFront(false);
        curve_out_.row.toFront(false);
    } else {
        stack(column, {&launch_mode_row_, &quantization_row_});
        velocity_.row.setBounds(quantization_row_.getBounds().removeFromRight(velocity_width));
        velocity_.row.toFront(false);
    }
    legato_.setBounds(column.withHeight(row_height - 3).withWidth(74));
    next_action_.setBounds(column.withHeight(row_height * NextActionEditor::narrow_rows));

    auto right = area.reduced(padding - 4, 6);
    // The curve is under the picture and has less of the height than that.
    const int part = std::clamp(right.getHeight() * 3 / 10, ClipCurves::least_curve, 120);
    const int curve = curves_.shows_curve() ? part : 0;
    const bool velocities = midi && curves_.shows_bars();
    notes_.set_lane(curves_.shows_chances() ? NoteEditorModel::Lane::chance
                                            : NoteEditorModel::Lane::velocity);
    if (velocities) {
        // The editor has them, under the row that says so.
        curves_.setBounds(right.withTop(right.getBottom() - part - ClipCurves::row_height)
                              .withHeight(ClipCurves::row_height));
        editor_.set_under(ClipCurves::row_height, part);
    } else {
        curves_.setBounds(view_.shown && !view_.offline
                              ? right.removeFromBottom(ClipCurves::row_height + curve)
                              : juce::Rectangle<int>());
        editor_.set_under(0, 0);
    }
    curves_.set_curve_left(midi ? NoteEditorView::keyboard_width : 0);
    if (!velocities && !curves_.getBounds().isEmpty()) {
        right.removeFromBottom(4);
    }
    editor_.setBounds(midi ? right : juce::Rectangle<int>());
    // Offline, what is wrong has the whole of it, and the buttons are in its middle.
    auto links = right.withTrimmedTop(right.getHeight() / 2 + 8)
                     .withHeight(button_height)
                     .withSizeKeepingCentre(std::min(right.getWidth(), 300), button_height);
    link_file_.setBounds(links.removeFromLeft((links.getWidth() - gap) * 2 / 5));
    links.removeFromLeft(gap);
    search_folder_.setBounds(links);
    auto bar = right.removeFromTop(button_height + 4).withTrimmedBottom(4);
    for (const auto& [button, width] :
         {std::pair{&delete_anchor_, 104}, {&downbeat_, 128}, {&add_anchor_, 122}}) {
        button->setBounds(bar.removeFromRight(width));
        bar.removeFromRight(gap);
    }
    if (!midi) {
        bar = right.removeFromTop(button_height + 4).withTrimmedBottom(4);
        bar.removeFromLeft(transients_width);
        std::vector<std::pair<juce::Component*, int>> controls{{&anchors_on_all_, 94},
                                                               {&quantize_, 64},
                                                               {&quantize_step_, 68},
                                                               {&quantize_strength_, 46}};
        // In Slices it is with the clip's own groove, which leaves less room here.
        if (view_.stretch_mode != engine::StretchMode::slices) {
            controls.emplace_back(&take_groove_, 128);
        }
        int others = 0;
        for (const auto& [control, width] : controls) {
            others += gap + width;
        }
        sensitivity_.setBounds(bar.removeFromLeft(
            std::clamp(bar.getWidth() - others, least_sensitivity_width, sensitivity_width)));
        for (const auto& [control, width] : controls) {
            bar.removeFromLeft(gap);
            control->setBounds(bar.removeFromLeft(width));
        }
    }
    waveform_.setBounds(right);
}

void ClipView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    auto area = getLocalBounds().reduced(margin, margin - 2);
    const look::PartStyle panel{.fill = look::panel};
    if (!view_.shown) {
        parts::paint_shape(g, area.toFloat(), panel, 4.0F);
        g.setFont(parts::font(look::usual_text));
        g.setColour(parts::to_juce(look::muted));
        g.drawText("Select a clip to see its properties.", area.reduced(padding, 0),
                   juce::Justification::centredLeft);
        return;
    }
    const auto settings = area.removeFromLeft(settings_width(view_));
    parts::paint_shape(g, settings.toFloat(), panel, 4.0F);
    area.removeFromLeft(gap);
    parts::paint_shape(g, area.toFloat(), panel, 4.0F);

    g.setColour(parts::to_juce(look::ink));
    g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    const auto heading = [&](const char* text, const juce::Component& first) {
        const int height = view_.midi ? narrow_heading : usual_heading;
        g.drawText(text, first.getX(), name_.row.getY() - height, first.getWidth(), height,
                   juce::Justification::centredLeft, true);
    };
    if (shows_own_page()) {
        if (view_.selected > 1) {
            heading((juce::String(view_.selected) + " clips").toRawUTF8(), name_.row);
        } else {
            heading("Clip", name_.row);
        }
        heading("Plays", start_.row);
        view_.on_timeline ? heading("On the Timeline", place_.row)
                          : heading("Launch", launch_mode_row_);
    }
    if (!view_.midi) {
        heading("Stretch", mode_);
        if (view_.stretch_mode == engine::StretchMode::slices) {
            heading("Groove", groove_);
        }
        if (!view_.offline) {
            g.drawText(chosen_text(), chosen_area(), juce::Justification::centredLeft, true);
            g.drawText("Transients", sensitivity_.getBounds().withX(waveform_.getX()).withWidth(transients_width),
                       juce::Justification::centredLeft, true);
            g.setFont(parts::font(look::usual_text));
            g.setColour(parts::to_juce(look::muted));
            // Where there is less room, without what it is about: the tempo is what is said.
            juce::String from(view_.tempo_from);
            if (parts::width_of(from, g.getCurrentFont())
                > static_cast<float>(tempo_from_area().getWidth())) {
                from = from.fromFirstOccurrenceOf(": ", false, false);
            }
            if (parts::width_of(from, g.getCurrentFont())
                <= static_cast<float>(tempo_from_area().getWidth())) {
                g.drawText(from, tempo_from_area(), juce::Justification::centredRight, true);
            }
        }
    }
    if (!message_.empty()) {
        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::warning));
        g.drawFittedText(juce::String(message_), message_area(), juce::Justification::centredLeft, 2);
    }
}

juce::Rectangle<int> ClipView::tempo_from_area() const
{
    // After what is chosen.
    const auto row = chosen_area();
    const float chosen =
        parts::width_of(chosen_text(), parts::font(look::usual_text, parts::Weight::semi_bold));
    return row.withLeft(
        std::min(row.getRight(), row.getX() + static_cast<int>(std::ceil(chosen)) + 2 * gap));
}

juce::Rectangle<int> ClipView::chosen_area() const
{
    return {waveform_.getX(), add_anchor_.getY(),
            std::max(0, add_anchor_.getX() - gap - waveform_.getX()), add_anchor_.getHeight()};
}

juce::Rectangle<int> ClipView::message_area() const
{
    if (view_.midi) {
        return tabs_.message_area() + tabs_.getPosition();
    }
    // Under the two columns that are the shortest.
    return {name_.row.getX(), loop_length_.row.getBottom() + 4,
            start_.row.getRight() - name_.row.getX(), message_height};
}

std::vector<PaintedPart> ClipView::painted_parts() const
{
    if (!view_.shown) {
        return {{.role = "text",
                 .name = "Hint",
                 .value = "Select a clip to see its properties.",
                 .bounds = getLocalBounds()}};
    }
    std::vector<PaintedPart> told;
    if (view_.selected > 1 && shows_own_page()) {
        told.push_back({.role = "text",
                        .name = "Clips selected",
                        .value = juce::String(view_.selected),
                        .bounds = name_.row.getBounds()});
    }
    if (!view_.midi && !view_.offline) {
        told.push_back(
            {.role = "text", .name = "Place chosen", .value = chosen_text(), .bounds = chosen_area()});
        if (!view_.tempo_from.empty()) {
            told.push_back({.role = "text",
                            .name = "Tempo from",
                            .value = juce::String(view_.tempo_from),
                            .bounds = tempo_from_area()});
        }
    }
    if (!message_.empty()) {
        told.push_back({.role = "text",
                        .name = "Message",
                        .value = juce::String(message_),
                        .bounds = message_area()});
    }
    return told;
}

// ---- Menus ---------------------------------------------------------------------

void ClipView::show_menu(juce::PopupMenu& menu, juce::Component& under)
{
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

void ClipView::add_shared_items(juce::PopupMenu& menu)
{
    // As it is now: the selection may be newer than what is shown.
    const ClipModel::View now = model_.view();
    if (!now.shown) {
        return;
    }
    juce::Component::SafePointer<ClipView> self(this);
    add_colour_menu(menu, now.colour, [self, target = now.target](auto colour) {
        if (self != nullptr) {
            self->done(self->model_.set_colour(target, colour));
        }
    });
    menu.addItem("Active", true, now.active, [self, target = now.target, active = now.active] {
        if (self != nullptr) {
            self->done(self->model_.set_active(target, !active));
        }
    });
}

void ClipView::show_colours()
{
    juce::Component::SafePointer<ClipView> self(this);
    const auto choose = [self, target = view_.target](std::optional<engine::Colour> colour) {
        return [self, target, colour] {
            if (self != nullptr) {
                self->done(self->model_.set_colour(target, colour));
            }
        };
    };
    juce::PopupMenu menu;
    menu.addItem("Track's colour", true, !view_.colour.has_value(), choose(std::nullopt));
    for (const NamedColour& named : colour_choices()) {
        juce::PopupMenu::Item item(juce::String(named.name));
        item.setColour(juce::Colour(named.colour.red, named.colour.green, named.colour.blue))
            .setTicked(view_.colour == named.colour)
            .setAction(choose(named.colour));
        menu.addItem(item);
    }
    show_menu(menu, colour_);
}

ClipModel::Part ClipView::part_or_all() const
{
    return part_ && part_of_ == view_.target
               ? ClipModel::Part{.from = part_->from, .to = part_->to}
               : ClipModel::Part{};
}

void ClipView::add_tempo_items(juce::PopupMenu& menu)
{
    juce::Component::SafePointer<ClipView> self(this);
    const auto target = view_.target;
    menu.addItem("Find the tempo again", true, false, [self, target] {
        if (self != nullptr) {
            self->done(self->model_.find_tempo_again(target));
        }
    });
    juce::PopupMenu follow;
    for (const auto& [name, how] : {std::pair{"An Anchor on every bar", ClipModel::Follow::bars},
                                    {"An Anchor on every beat", ClipModel::Follow::beats}}) {
        follow.addItem(name, true, false, [self, target, how] {
            if (self != nullptr) {
                self->done(self->model_.follow_beats(target, how));
            }
        });
    }
    menu.addSubMenu("Follow the beats", follow);
}

void ClipView::show_fits()
{
    juce::Component::SafePointer<ClipView> self(this);
    juce::PopupMenu menu;
    for (const int bars : {1, 2, 4, 8, 16}) {
        menu.addItem(juce::String(bars) + (bars == 1 ? " bar" : " bars"), true, false,
                     [self, bars, target = view_.target] {
                         if (self != nullptr) {
                             self->done(self->model_.fit_to_bars(target, bars));
                         }
                     });
    }
    menu.addSeparator();
    add_tempo_items(menu);
    show_menu(menu, fit_);
}

void ClipView::show_wave_menu(double position, std::optional<std::size_t> anchor,
                              std::optional<std::size_t> transient)
{
    juce::Component::SafePointer<ClipView> self(this);
    const auto target = view_.target;
    // Where the pointer is, in the clip (AUD-24).
    const std::optional<engine::Tick> tick = model_.tick_at(target, position);
    juce::PopupMenu menu;
    const auto add_sight = [&] {
        menu.addSeparator();
        menu.addItem("Show the whole waveform", !waveform_.zoom().shows_all(), false, [self] {
            if (self != nullptr) {
                self->waveform_.show_all();
            }
        });
    };
    const auto add_transients = [&] {
        menu.addItem("Add transient here", !transient.has_value(), false, [self, target, position] {
            if (self != nullptr) {
                self->done(self->model_.add_transient(target, position));
            }
        });
        menu.addItem("Delete transient", transient.has_value(), false,
                     [self, target, index = transient.value_or(0)] {
                         if (self != nullptr) {
                             self->done(self->model_.delete_transient(target, index));
                         }
                     });
    };
    if (view_.offline) {
        return;
    }
    if (!tick) { // it is not stretched
        add_transients();
        add_sight();
        show_menu(menu, waveform_);
        return;
    }
    menu.addItem("Add Anchor here", !anchor.has_value(), false, [self, target, tick = *tick] {
        if (self != nullptr) {
            self->done(self->model_.add_anchor(target, tick));
        }
    });
    menu.addItem("Delete Anchor", anchor.has_value() && view_.anchors.size() > 1, false,
                 [self, target, index = anchor.value_or(0)] {
                     if (self != nullptr) {
                         self->done(self->model_.delete_anchor(target, index));
                     }
                 });
    menu.addSeparator();
    add_transients();
    menu.addSeparator();
    menu.addItem("Set downbeat here", true, false, [self, target, tick = *tick] {
        if (self != nullptr) {
            self->done(self->model_.set_downbeat(target, tick));
        }
    });
    juce::PopupMenu fits;
    for (const int bars : {1, 2, 4, 8, 16}) {
        fits.addItem(juce::String(bars) + (bars == 1 ? " bar" : " bars"), true, false,
                     [self, bars, target] {
                         if (self != nullptr) {
                             self->done(self->model_.fit_to_bars(target, bars));
                         }
                     });
    }
    menu.addSubMenu("Fit to", fits);
    add_tempo_items(menu);
    add_sight();
    show_menu(menu, waveform_);
}

} // namespace evenflow::app
