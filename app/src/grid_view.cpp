// SPDX-License-Identifier: AGPL-3.0-or-later

#include "grid_view.hpp"
#include "colour_menu.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>
#include "juce_text.hpp"
#include "keyboard_focus.hpp"
#include "painted_parts.hpp"
#include "slot_painter.hpp"
#include "track_text.hpp"

#include <evenflow/app/clip_model.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace evenflow::app {

namespace {

// How far along a bar of this width is, as it is drawn: still a part of it, from 0 to 1.
double in_whole_pixels(double progress, int width)
{
    return width > 0 ? std::floor(progress * width) / width : 0.0;
}

namespace layout = grid_layout;

constexpr int refreshes_per_second = 30;
// How often a second the strip of all tracks and the next change are looked at.
constexpr int slow_refreshes = 10;
constexpr int fold_width = 24;
constexpr int stop_width = 26;
constexpr int button_width = 78; // + Track
constexpr int returns_bar_height = 26;
constexpr int more_width = 74; // "2 more", beside the bar
// A Slot's or Scene's left edge launches it when pressed (GRID-4); the rest of
// it selects and starts a drag.
constexpr int launch_zone = 24;
// A drag starts after the mouse has moved this far.
constexpr int drag_threshold = 6;

std::optional<juce::Colour> colour_of_part(const std::optional<engine::Colour>& colour)
{
    return colour ? std::optional(juce::Colour(colour->red, colour->green, colour->blue))
                  : std::nullopt;
}

juce::String kind_of(const GridModel& model, std::size_t track)
{
    return model.is_group(track)        ? "Group"
           : model.is_return(track)     ? "Return"
           : model.is_midi_track(track) ? "MIDI"
                                        : "Audio";
}

const juce::String midi_files = "*.mid;*.midi";

// Text on a colour the user chose is dark or light by it (UI-62).
juce::Colour text_on(juce::Colour back)
{
    return parts::to_juce(look::text_on(
        {.red = back.getRed(), .green = back.getGreen(), .blue = back.getBlue()}));
}

juce::Colour colour_or(const std::optional<engine::Colour>& colour, juce::Colour otherwise)
{
    return colour ? juce::Colour(colour->red, colour->green, colour->blue) : otherwise;
}

} // namespace

// Folds a Group and unfolds it: a triangle, which points down at what is shown
// and to the right when that is folded away.
class GridView::FoldButton final : public juce::Button {
public:
    FoldButton() : juce::Button("Fold") {}

    void show(const juce::String& group, bool folded, bool on_light)
    {
        const juce::String title = (folded ? "Unfold " : "Fold ") + group;
        if (title != getTitle()) {
            setTitle(title);
            setTooltip(folded ? "Shows the tracks in this Group" : "Hides the tracks in this Group");
        }
        if (std::exchange(folded_, folded) != folded
            || std::exchange(on_light_, on_light) != on_light) {
            repaint();
        }
    }

private:
    void paintButton(juce::Graphics& g, bool, bool) override
    {
        const auto box = getLocalBounds().withTrimmedLeft(7).withTrimmedTop(6).toFloat()
                             .withWidth(12.0f);
        juce::Path triangle;
        const auto middle = box.getCentre();
        if (folded_) {
            triangle.addTriangle(middle.translated(-4.0f, -6.0f), middle.translated(-4.0f, 6.0f),
                                 middle.translated(4.0f, 0.0f));
        } else {
            triangle.addTriangle(middle.translated(-6.0f, -4.0f), middle.translated(6.0f, -4.0f),
                                 middle.translated(0.0f, 4.0f));
        }
        g.setColour(parts::to_juce(on_light_ ? look::ink_on_light : look::ink));
        g.fillPath(triangle);
    }

    bool folded_ = false;
    bool on_light_ = false;
};

// Stops a track's clip, or those of a Group's tracks: a square beside the name.
class GridView::TrackStop final : public juce::Button {
public:
    TrackStop() : juce::Button("Stop") {}

    void show(const juce::String& track, bool on_light)
    {
        setTitle("Stop " + track);
        if (std::exchange(on_light_, on_light) != on_light) {
            repaint();
        }
    }

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const float size = over || down ? 11.0f : 9.0f;
        g.setColour(parts::to_juce(on_light_ ? look::ink_on_light : look::ink));
        g.fillRect(getLocalBounds().withTrimmedTop(6).toFloat().withSizeKeepingCentre(size, size));
    }

    bool on_light_ = false;
};

// ---- The parts that scroll -------------------------------------------------

// The names over the columns: those of the tracks, which scroll with them, or those of
// the Returns and Main, which stay at the right (UI-71).
class GridView::Header final : public juce::Component, public PaintsParts {
public:
    Header(GridView& owner, bool pinned) : owner_(owner), pinned_(pinned) {}

    struct Place {
        std::optional<std::size_t> track; // none: Main
        juce::Rectangle<int> bounds;
        parts::HeadPicture picture;
        std::optional<GridModel::WaitingAction> waiting; // under it, in Perform (UI-101)
        GridModel::Side side{};
        friend bool operator==(const Place&, const Place&) = default;
    };

    [[nodiscard]] std::vector<Place> places() const
    {
        const GridModel& model = owner_.model_;
        std::vector<Place> places;
        if (pinned_) {
            const auto returns = owner_.returns();
            const std::size_t first = owner_.shared_.first_return();
            const auto bounds = [this](std::size_t place) {
                return juce::Rectangle<int>(owner_.plan_.pinned_column_x(place)
                                                - owner_.plan_.pinned_x,
                                            0, owner_.plan_.pinned_column,
                                             owner_.sizes_.head_height);
            };
            for (std::size_t n = 0; n < owner_.plan_.returns_seen && first + n < returns.size();
                 ++n) {
                const auto& track = returns[first + n];
                places.push_back({track, bounds(n), picture_of(track), {}});
            }
            parts::HeadPicture main;
            main.name = "Main";
            main.colour = look::muted;
            main.selected = model.selection().kind == GridModel::Selection::Kind::main;
            places.push_back({std::nullopt, bounds(owner_.plan_.returns_seen), main, {}});
            return places;
        }
        const auto columns = owner_.columns();
        for (std::size_t column = 0; column < columns.size(); ++column) {
            const std::size_t track = columns[column];
            Place place{track,
                        {owner_.columns_.x(column), 0, owner_.columns_.width(column),
                         owner_.sizes_.head_height},
                        picture_of(track),
                        owner_.sizes_.waiting_height > 0 ? model.waiting_action(track)
                                                         : std::nullopt,
                        model.side(track)};
            const auto next = column + 1 < columns.size()
                                  ? model.groups_over(columns[column + 1])
                                  : std::vector<std::size_t>{};
            const auto groups = model.groups_over(track);
            for (std::size_t n = 0; n < groups.size(); ++n) {
                if (groups[n] != track) {
                    place.picture.groups.push_back(
                        {model.track_colour(groups[n]).value_or(look::muted),
                         n < next.size() && next[n] == groups[n]});
                }
            }
            place.picture.room_left = model.is_group(track) ? fold_width : 0;
            place.picture.room_right = stop_width;
            places.push_back(std::move(place));
        }
        return places;
    }

    void repaint_changed(bool all)
    {
        auto now = places();
        if (all || now != seen_) {
            repaint();
            seen_ = std::move(now);
        }
    }

    void paint(juce::Graphics& g) override
    {
        for (const Place& place : places()) {
            if (place.bounds.expanded(layout::track_gap, 0).intersects(g.getClipBounds())) {
                parts::paint_head(g, place.bounds.toFloat(), place.picture, owner_.large());
                paint_side(g, place);
                paint_waiting(g, place);
            }
        }
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        const Drag& drag = owner_.drag_;
        if (drag.kind != Drag::Kind::track || !drag.active) {
            return;
        }
        const auto from = owner_.model_.track_position(drag.track);
        if (!from || owner_.model_.is_return(*from) != pinned_) {
            return;
        }
        const auto drop = owner_.model_.track_drop(*from, owner_.track_point(drag.pointer));
        if (!drop) {
            return;
        }
        // The line where it goes, and the Group that it goes into.
        g.setColour(parts::to_juce(look::live));
        int x = 0;
        for (const Place& place : places()) {
            if (place.track && *place.track < drop->position) {
                x = place.bounds.getRight();
            }
        }
        g.fillRect(x, 0, layout::track_gap + 1, getHeight());
        if (drop->group) {
            const auto group = owner_.model_.track_position(*drop->group);
            for (const Place& place : places()) {
                if (group && place.track == group) {
                    g.drawRect(place.bounds, 2);
                }
            }
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        for (const Place& place : places()) {
            PaintedPart part;
            part.role = "track";
            part.name = place.picture.name;
            part.value = place.track ? kind_of(owner_.model_, *place.track) : "Main";
            part.bounds = place.bounds;
            if (place.track) {
                part.colour = colour_of_part(owner_.model_.track_colour(*place.track));
            }
            part.selected = place.picture.selected;
            parts.push_back(part);
            if (says_side(place)) {
                parts.push_back({.role = "timeline",
                                 .name = place.picture.name,
                                 .value = place.side.plays.empty() ? "nothing plays"
                                                                   : utf8(place.side.plays),
                                 .bounds = side_bounds(place)});
            }
            if (place.waiting) {
                parts.push_back({.role = "next action",
                                 .name = place.picture.name,
                                 .value = utf8(place.waiting->left) + " "
                                          + utf8(place.waiting->coming),
                                 .bounds = waiting_bounds(place)});
            }
        }
        return parts;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        owner_.grabKeyboardFocus();
        owner_.end_drag();
        owner_.show_message({}); // what the last action said is old now
        const auto place = place_at(event.x);
        if (!place) {
            owner_.model_.clear_selection();
            owner_.repaint();
            return;
        }
        pressed_among_several_ = false;
        if (!place->track) {
            owner_.model_.select_main();
            if (event.mods.isPopupMenu()) {
                owner_.show_selection_menu();
            }
            owner_.repaint();
            return;
        }
        const std::size_t track = *place->track;
        if (event.mods.isPopupMenu()) {
            owner_.model_.pick_track(track);
            owner_.show_selection_menu();
        } else if (event.mods.isCommandDown()) {
            owner_.model_.toggle_track(track);
        } else if (event.mods.isShiftDown()) {
            owner_.model_.select_tracks_to(track);
        } else {
            // All that are selected may be dragged: one is selected alone when
            // the button comes up.
            pressed_among_several_ = owner_.model_.is_track_selected(track)
                                     && owner_.model_.selected_tracks().size() > 1;
            owner_.model_.pick_track(track);
            owner_.drag_ = Drag::started(Drag::Kind::track, owner_.model_.track_id(track), {});
        }
        owner_.repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        if (const auto place = place_at(event.x);
            place && place->track && !event.mods.isPopupMenu()) {
            owner_.begin_rename(
                {RenameTarget::Kind::track, owner_.model_.track_id(*place->track), {}});
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (owner_.goes_far_enough(Drag::Kind::track, event)) {
            owner_.drag_.active = true;
            owner_.drag_.pointer = event.getEventRelativeTo(&owner_).getPosition();
            repaint();
        }
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (owner_.drag_.kind == Drag::Kind::track && owner_.drag_.active) {
            owner_.drag_.pointer = event.getEventRelativeTo(&owner_).getPosition();
            owner_.finish_drag(event.getPosition());
        } else if (owner_.drag_.kind == Drag::Kind::track && pressed_among_several_) {
            if (const auto track = owner_.model_.track_position(owner_.drag_.track)) {
                owner_.model_.select_track(*track);
            }
        }
        owner_.end_drag();
        repaint();
    }

private:
    [[nodiscard]] juce::Rectangle<int> waiting_bounds(const Place& place) const
    {
        return place.bounds.withY(place.bounds.getBottom() + owner_.sizes_.timeline_height)
            .withHeight(std::max(0, owner_.sizes_.waiting_height - layout::gap));
    }
    [[nodiscard]] juce::Rectangle<int> side_bounds(const Place& place) const
    {
        return place.bounds.withY(place.bounds.getBottom())
            .withHeight(std::max(0, owner_.sizes_.timeline_height - layout::gap));
    }
    // Whether it plays its Timeline. One that is with the Grid has a button there instead.
    [[nodiscard]] bool says_side(const Place& place) const
    {
        return !pinned_ && owner_.sizes_.timeline_height > 0 && place.track
               && !owner_.model_.is_group(*place.track) && place.side.on_timeline
               && !place.side.with_grid;
    }
    void paint_side(juce::Graphics& g, const Place& place) const
    {
        if (pinned_ || owner_.sizes_.timeline_height == 0) {
            return;
        }
        auto area = side_bounds(place);
        parts::paint_shape(g, area.toFloat(), {.fill = look::bar}, 0.0F);
        if (!says_side(place)) {
            return;
        }
        // Clips along the time.
        const bool plays = !place.side.plays.empty();
        g.setColour(parts::to_juce(plays ? look::ink : look::muted));
        const auto x = static_cast<float>(area.getX() + 7);
        const auto y = static_cast<float>(area.getCentreY());
        g.fillRect(x, y - 5.0F, 7.0F, 2.0F);
        g.fillRect(x + 4.0F, y - 1.0F, 9.0F, 2.0F);
        g.fillRect(x + 1.0F, y + 3.0F, 6.0F, 2.0F);
        g.setFont(parts::font(owner_.large() ? 17.0F : look::usual_text,
                              parts::Weight::semi_bold));
        g.drawText(plays ? utf8(place.side.plays) : juce::String("-"),
                   area.withTrimmedLeft(25).withTrimmedRight(3), juce::Justification::centredLeft,
                   true);
    }
    void paint_waiting(juce::Graphics& g, const Place& place) const
    {
        if (pinned_ || owner_.sizes_.waiting_height == 0) {
            return;
        }
        auto area = waiting_bounds(place);
        parts::paint_shape(g, area.toFloat(), {.fill = look::bar}, 0.0F);
        area = area.withTrimmedLeft(7).withTrimmedRight(4);
        if (!place.waiting) {
            g.setColour(parts::to_juce(look::muted));
            g.fillRect(area.getX(), area.getCentreY() - 1, 10, 2);
            return;
        }
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font(20.0F, parts::Weight::bold));
        g.drawText(utf8(place.waiting->left), area.removeFromTop(24),
                   juce::Justification::centredLeft, false);
        g.setFont(parts::font(15.0F));
        g.drawText(utf8(place.waiting->coming), area, juce::Justification::centredLeft, true);
    }

    [[nodiscard]] parts::HeadPicture picture_of(std::size_t track) const
    {
        parts::HeadPicture picture;
        picture.name = utf8(owner_.model_.track_name(track));
        picture.colour = owner_.model_.track_colour(track).value_or(look::muted);
        picture.selected = owner_.model_.is_track_selected(track);
        return picture;
    }

    [[nodiscard]] std::optional<Place> place_at(int x) const
    {
        for (const Place& place : places()) {
            if (x >= place.bounds.getX() && x < place.bounds.getRight()) {
                return place;
            }
        }
        return std::nullopt;
    }

    GridView& owner_;
    bool pinned_ = false;
    bool pressed_among_several_ = false;
    std::vector<Place> seen_;
};

namespace {
// What a pad can be mapped to, and what of it is (UI-158).
void paint_mappable(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& pad)
{
    auto style = look::can_be_mapped(look::Source::note);
    style.line_width = pad.isEmpty() ? 1.0F : 2.0F;
    parts::paint_shape(g, bounds.toFloat(), style);
    if (pad.isEmpty()) {
        return;
    }
    const auto font = parts::font(look::smallest_text, parts::Weight::bold);
    const int width = juce::roundToInt(parts::width_of(pad, font)) + 9;
    const auto sign = bounds.reduced(3).removeFromRight(width).withSizeKeepingCentre(
        width, std::min(18, bounds.getHeight() - 6));
    g.setColour(parts::to_juce(look::source_colour(look::Source::note)));
    g.fillRoundedRectangle(sign.toFloat(), 3.0F);
    g.setColour(parts::to_juce(look::ink_on_light));
    g.setFont(font);
    g.drawText(pad, sign, juce::Justification::centred, false);
}
} // namespace

// The Slots.
class GridView::Body final : public juce::Component, public PaintsParts {
public:
    explicit Body(GridView& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override
    {
        for (const SeenSlot& one : owner_.visible_slots()) {
            if (one.bounds.expanded(layout::gap).intersects(g.getClipBounds())) {
                parts::paint_slot(g, one.bounds.toFloat(), one.slot, one.group, one.selected,
                                  owner_.large());
                if (one.mappable) {
                    paint_mappable(g, one.bounds,
                                   one.pad ? juce::String(*one.pad) : juce::String());
                }
            }
        }
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        const Drag& drag = owner_.drag_;
        if (drag.kind == Drag::Kind::from_timeline) {
            paint_carried(g, drag);
        }
        if (drag.kind != Drag::Kind::clip || !drag.active) {
            return;
        }
        const auto from_track = owner_.model_.track_position(drag.track);
        const auto from_scene = owner_.model_.scene_position(drag.scene);
        if (!from_track || !from_scene) {
            return;
        }
        const auto point = owner_.body_point(drag.pointer);
        const auto target = owner_.cell_at(point);
        if (const auto bounds = target ? owner_.bounds_of(*target) : std::nullopt) {
            const bool fits = !owner_.model_.is_group(target->track)
                              && owner_.model_.is_midi_track(target->track)
                                     == owner_.model_.is_midi_track(*from_track);
            g.setColour(fits ? parts::to_juce(look::live) : parts::to_juce(look::warning));
            g.drawRoundedRectangle(bounds->toFloat(), 3.0f, 2.0f);
        }
        // The clip, following the pointer.
        const auto slot = owner_.model_.slot(*from_track, *from_scene);
        paint_ghost(g, point, colour_or(slot.colour, parts::to_juce(look::muted)),
                    (drag.copy ? "+ " : "")
                        + (drag.clips.count() > 1 ? juce::String(drag.clips.count()) + " clips"
                                                  : utf8(slot.name)));
    }

    void paint_ghost(juce::Graphics& g, juce::Point<int> at, juce::Colour colour,
                     const juce::String& says) const
    {
        const auto ghost = juce::Rectangle<int>(owner_.plan_.column, owner_.sizes_.slot_height)
                               .withCentre(at);
        g.setColour(colour.withAlpha(0.7f));
        g.fillRoundedRectangle(ghost.toFloat(), 3.0f);
        g.setColour(text_on(colour));
        g.drawText(says, ghost.reduced(8, 0).toFloat(), juce::Justification::centredLeft, true);
    }

    // Clips from the Timeline, over the Slot that the first would go into.
    void paint_carried(juce::Graphics& g, const Drag& drag) const
    {
        const auto point = owner_.body_point(drag.pointer);
        const auto target = owner_.cell_at(point);
        if (const auto bounds = target ? owner_.bounds_of(*target) : std::nullopt) {
            const bool fits = !owner_.model_.is_group(target->track)
                              && owner_.model_.is_midi_track(target->track)
                                     == drag.clips.rows.front().midi;
            g.setColour(parts::to_juce(fits ? look::live : look::warning));
            g.drawRoundedRectangle(bounds->toFloat(), 3.0f, 2.0f);
        }
        const auto& first = drag.clips.rows.front().clips.front();
        const std::size_t count = drag.clips.count();
        paint_ghost(g, point, parts::to_juce(look::muted),
                    "+ " + (count > 1 ? juce::String(count) + " clips"
                                      : utf8(first.clip->name)));
    }

    // Each is named by its track and Scene, and shows its clip.
    std::vector<PaintedPart> painted_parts() const override
    {
        using Kind = GridModel::Selection::Kind;
        const GridModel& model = owner_.model_;
        const auto selection = model.selection();
        const bool slot_selected =
            selection.kind == Kind::clip || selection.kind == Kind::empty_slot;
        const auto several = model.selected_slots();
        std::vector<PaintedPart> parts;
        const auto columns = owner_.columns();
        for (std::size_t column = 0; column < columns.size(); ++column) {
            const std::size_t track = columns[column];
            for (std::size_t scene = 0; scene < owner_.scenes_shown(); ++scene) {
                const auto slot = model.slot(track, scene);
                PaintedPart part;
                part.role = "slot";
                part.name = utf8(model.track_name(track)) + ", "
                            + utf8(model.scene_label(scene));
                if (slot.filled) {
                    part.value = utf8(slot.name) + (slot.offline ? " (offline)" : "");
                    if (slot.launch_mode != engine::LaunchMode::trigger) {
                        part.value << ", " << juce::String(launch_mode_name(slot.launch_mode));
                    }
                    if (slot.reversed) {
                        part.value << ", reversed";
                    }
                    if (slot.frozen) {
                        part.value << ", frozen";
                    }
                    if (slot.next_action) {
                        part.value << ", Next Action";
                    }
                    if (!slot.next_left.empty()) {
                        part.value << " in " << juce::String(slot.next_left);
                    }
                    if (!slot.active) {
                        part.value << ", off";
                    }
                    part.colour = colour_of_part(slot.colour);
                }
                part.bounds = owner_.slot_bounds(column, scene);
                part.on = slot.playing;
                part.pending = slot.pending;
                part.selected =
                    (slot_selected && selection.track == track && selection.scene == scene)
                    || std::ranges::binary_search(several, GridModel::SlotPlace{track, scene});
                parts.push_back(part);
                if (owner_.maps()) {
                    if (const auto pad = owner_.controllers_->pad_of(
                            {model.track_id(track), model.scene_id(scene)})) {
                        parts.push_back({.role = "marker",
                                         .name = "Pad of " + part.name,
                                         .value = juce::String(*pad),
                                         .bounds = part.bounds});
                    }
                }
                if (slot.playing) {
                    parts.push_back({.role = "progress",
                                     .name = part.name,
                                     .value = juce::String(100.0 * in_whole_pixels(
                                                               slot.progress, part.bounds.getWidth()),
                                                           1)
                                              + " %",
                                     .bounds = part.bounds});
                }
                for (const auto& [role, left] : {std::pair{"starts in", slot.pending_left},
                                                 {"stops in", slot.stop_left}}) {
                    if (!left.empty()) {
                        parts.push_back({.role = role,
                                         .name = part.name,
                                         .value = juce::String(left),
                                         .bounds = part.bounds});
                    }
                }
                if (slot.adds_notes) {
                    parts.push_back({.role = "add notes",
                                     .name = part.name,
                                     .value = *slot.adds_notes ? "adds what is played" : "",
                                     .bounds = part.bounds.withLeft(part.bounds.getRight()
                                                                    - parts::add_notes_width),
                                     .on = *slot.adds_notes});
                }
                if (slot.record != GridModel::SlotView::Record::no) {
                    using Record = GridModel::SlotView::Record;
                    const bool can = slot.record == Record::can;
                    juce::String words = utf8(slot.record_words);
                    if (!slot.record_more.empty()) {
                        words << ", " << utf8(slot.record_more);
                    }
                    parts.push_back({.role = can                             ? "record control"
                                             : slot.record == Record::waits ? "waits to record"
                                                                             : "records",
                                     .name = part.name,
                                     .value = words,
                                     .bounds = can ? part.bounds.withWidth(launch_zone)
                                                   : part.bounds,
                                     .on = slot.record == Record::records
                                           || slot.record == Record::ends,
                                     .pending = slot.record == Record::waits
                                                || slot.record == Record::ends});
                }
                if (slot.stop_mark) {
                    PaintedPart mark;
                    mark.role = "stop mark";
                    mark.name = part.name;
                    mark.bounds = part.bounds.withWidth(launch_zone);
                    parts.push_back(mark);
                }
            }
        }
        return parts;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        owner_.grabKeyboardFocus();
        owner_.end_drag();
        owner_.show_message({}); // what the last action said is old now
        const auto cell = owner_.cell_at(event.getPosition());
        if (!cell) {
            owner_.model_.clear_selection();
            owner_.repaint();
            return;
        }
        GridModel& model = owner_.model_;
        if (event.mods.isPopupMenu()) {
            model.pick_slot(cell->track, cell->scene);
            owner_.repaint();
            owner_.show_selection_menu();
            return;
        }
        if (event.mods.isCommandDown() || event.mods.isShiftDown()) {
            // Ctrl held for a drag copies, so a click with it counts when the button comes up.
            toggles_ = event.mods.isCommandDown();
            if (!toggles_) {
                model.select_slots_to(cell->track, cell->scene);
            }
            if (model.holds_clip(cell->track, cell->scene)) {
                owner_.drag_ = Drag::started(Drag::Kind::clip, model.track_id(cell->track),
                                             model.scene_id(cell->scene));
            }
            owner_.repaint();
            return;
        }
        // Several that are selected may be dragged: one is selected alone when the button comes up.
        pressed_among_several_ = model.selected_slots().size() > 1
                                 && model.is_slot_selected(cell->track, cell->scene)
                                 && !on_launch_zone(*cell, event.x);
        if (pressed_among_several_) {
            model.pick_slot(cell->track, cell->scene);
        } else {
            model.select_slot(cell->track, cell->scene);
        }
        owner_.repaint();
        if (owner_.pick_selected()) {
            return;
        }
        if (model.is_group(cell->track)) {
            // Nothing goes in a Group's Slot (GRP-3), but its tracks' clips are
            // launched from there (GRP-6).
            if (on_launch_zone(*cell, event.x)) {
                model.press_launch(cell->track, cell->scene);
            }
        } else if (model.slot(cell->track, cell->scene).adds_notes
                   && owner_.bounds_of(*cell)->getRight() - event.x <= parts::add_notes_width) {
            model.press_add_notes(cell->track, cell->scene);
        } else if (model.slot(cell->track, cell->scene).filled) {
            if (on_launch_zone(*cell, event.x)) {
                model.press_launch(cell->track, cell->scene);
            } else if (model.holds_clip(cell->track, cell->scene)) {
                owner_.drag_ = Drag::started(Drag::Kind::clip, model.track_id(cell->track),
                                             model.scene_id(cell->scene));
            }
        } else if (const auto record = model.slot(cell->track, cell->scene).record;
                   record != GridModel::SlotView::Record::no
                   && (record != GridModel::SlotView::Record::can
                       || on_launch_zone(*cell, event.x))) {
            // Its own control. What waits or records can be hit anywhere (GRID-72).
            model.press_record(cell->track, cell->scene);
            owner_.tell_remark();
        } else if (on_launch_zone(*cell, event.x)
                   && model.slot(cell->track, cell->scene).stop_mark) {
            model.stop(cell->track);
        } else if (model.is_midi_track(cell->track)) {
            // An empty Slot of a MIDI Track makes an empty clip; the menu imports a file.
            owner_.make_midi_clip(*cell);
        } else {
            owner_.choose_file(*cell);
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!owner_.goes_far_enough(Drag::Kind::clip, event)) {
            return;
        }
        if (!owner_.drag_.active) {
            beginDragAutoRepeat(40); // so that resting over the switch is seen
            toggles_ = false;
            const auto track = owner_.model_.track_position(owner_.drag_.track);
            const auto scene = owner_.model_.scene_position(owner_.drag_.scene);
            if (track && scene) {
                if (!owner_.model_.is_slot_selected(*track, *scene)) {
                    owner_.model_.select_slot(*track, *scene); // it goes alone
                }
                owner_.drag_.clips = owner_.model_.selected_slots().size() > 1
                                         ? owner_.model_.copied_slots()
                                         : owner_.model_.copied(*track, *scene);
            }
        }
        owner_.drag_.active = true;
        owner_.drag_.copy = event.mods.isAltDown() || event.mods.isCtrlDown();
        owner_.drag_.pointer = event.getEventRelativeTo(&owner_).getPosition();
        owner_.drag_.away = carries(Carry::over, event);
        repaint();
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        owner_.model_.release_launch();
        if (owner_.drag_.kind == Drag::Kind::clip && owner_.drag_.active) {
            owner_.drag_.copy = event.mods.isAltDown() || event.mods.isCtrlDown();
            if (!carries(Carry::drop, event)) {
                owner_.finish_drag(event.getPosition());
            }
        } else if (const auto cell = owner_.cell_at(event.getMouseDownPosition()); cell && toggles_) {
            owner_.model_.toggle_slot(cell->track, cell->scene);
        } else if (cell && pressed_among_several_) {
            owner_.model_.select_slot(cell->track, cell->scene);
        }
        toggles_ = false;
        pressed_among_several_ = false;
        owner_.end_drag();
        owner_.repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        const auto cell = owner_.cell_at(event.getPosition());
        if (cell && !event.mods.isPopupMenu()
            && owner_.model_.holds_clip(cell->track, cell->scene)
            && !on_launch_zone(*cell, event.x)) {
            owner_.begin_rename({RenameTarget::Kind::clip, owner_.model_.track_id(cell->track),
                                 owner_.model_.scene_id(cell->scene)});
        }
    }

private:
    // Whether the clip is over the Timeline, or was dropped there.
    [[nodiscard]] bool carries(Carry what, const juce::MouseEvent& event) const
    {
        return owner_.on_carry && !owner_.drag_.clips.rows.empty()
               && owner_.on_carry(what, event.getScreenPosition(), owner_.drag_.clips,
                                  event.mods.isAltDown());
    }

    [[nodiscard]] bool on_launch_zone(Cell cell, int x) const
    {
        const auto bounds = owner_.bounds_of(cell);
        return bounds && x - bounds->getX() < launch_zone;
    }

    bool toggles_ = false; // pressed with Ctrl, and not dragged yet
    bool pressed_among_several_ = false;
    GridView& owner_;
};

// The Scene launch controls.
class GridView::Scenes final : public juce::Component, public PaintsParts {
public:
    explicit Scenes(GridView& owner) : owner_(owner) {}

    [[nodiscard]] std::vector<parts::ScenePicture> pictures() const
    {
        const GridModel& model = owner_.model_;
        const auto selection = model.selection();
        std::vector<parts::ScenePicture> pictures;
        for (std::size_t scene = 0; scene < owner_.scenes_shown(); ++scene) {
            parts::ScenePicture picture;
            picture.number = juce::String(scene + 1);
            picture.name = utf8(model.scene_name(scene));
            picture.time = utf8(model.scene_time_label(scene));
            picture.colour = model.scene_colour(scene);
            picture.plays = model.scene_plays(scene);
            picture.waits = model.scene_pending(scene);
            picture.left = utf8(model.scene_pending_left(scene));
            picture.selected = selection.kind == GridModel::Selection::Kind::scene
                               && selection.scene == scene;
            pictures.push_back(std::move(picture));
        }
        return pictures;
    }

    [[nodiscard]] juce::Rectangle<int> bounds_of(std::size_t scene) const
    {
        const int height = owner_.sizes_.slot_height;
        return {0, layout::row_y(scene, height), getWidth(), height};
    }

    void repaint_changed(bool all)
    {
        auto now = pictures();
        if (all || now.size() != seen_.size()) {
            repaint();
        } else {
            for (std::size_t scene = 0; scene < now.size(); ++scene) {
                if (now[scene] != seen_[scene]) {
                    repaint(bounds_of(scene));
                }
            }
        }
        seen_ = std::move(now);
    }

    void paint(juce::Graphics& g) override
    {
        const auto shown = pictures();
        for (std::size_t scene = 0; scene < shown.size(); ++scene) {
            if (bounds_of(scene).intersects(g.getClipBounds())) {
                parts::paint_scene(g, bounds_of(scene).toFloat(), shown[scene], owner_.large());
                if (owner_.maps()) {
                    paint_mappable(g, bounds_of(scene),
                                   utf8(owner_.controllers_->mark_of(
                                       owner_.model_.scene_id(scene))));
                }
            }
        }
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        const Drag& drag = owner_.drag_;
        if (drag.kind != Drag::Kind::scene || !drag.active) {
            return;
        }
        const auto from = owner_.model_.scene_position(drag.scene);
        if (!from) {
            return;
        }
        const std::size_t to =
            layout::row_drop_index(owner_.body_point(drag.pointer).y, owner_.scenes_.size(),
                                   owner_.sizes_.slot_height);
        const int slot = owner_.sizes_.slot_height;
        const int y = layout::row_y(to, slot) + (to < *from ? 0 : slot);
        g.setColour(parts::to_juce(look::live));
        g.fillRect(0, y - 1, getWidth(), 3);
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        const GridModel& model = owner_.model_;
        const auto selection = model.selection();
        std::vector<PaintedPart> parts;
        for (std::size_t scene = 0; scene < owner_.scenes_shown(); ++scene) {
            PaintedPart part;
            part.role = "scene";
            part.name = utf8(model.scene_label(scene));
            part.value = utf8(model.scene_name(scene));
            if (const auto time = utf8(model.scene_time_label(scene)); time.isNotEmpty()) {
                part.value << (part.value.isEmpty() ? "" : ", ") << time;
            }
            part.bounds = bounds_of(scene);
            part.on = model.scene_plays(scene);
            part.colour = colour_of_part(model.scene_colour(scene));
            part.pending = model.scene_pending(scene);
            part.selected = selection.kind == GridModel::Selection::Kind::scene
                            && selection.scene == scene;
            parts.push_back(part);
        }
        return parts;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        owner_.grabKeyboardFocus();
        owner_.end_drag();
        owner_.show_message({}); // what the last action said is old now
        const auto scene = owner_.scene_at(event.y);
        if (!scene) {
            owner_.model_.clear_selection();
            owner_.repaint();
            return;
        }
        owner_.model_.select_scene(*scene);
        owner_.repaint();
        if (event.mods.isPopupMenu()) {
            owner_.show_selection_menu();
        } else if (owner_.pick_selected()) {
            return;
        } else if (event.x < launch_zone) {
            owner_.model_.launch_scene(*scene);
            owner_.reveal_selected_scene();
        } else {
            owner_.drag_ = Drag::started(Drag::Kind::scene, {}, owner_.model_.scene_id(*scene));
        }
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        if (const auto scene = owner_.scene_at(event.y);
            scene && event.x >= launch_zone && !event.mods.isPopupMenu()) {
            owner_.begin_rename({RenameTarget::Kind::scene, {}, owner_.model_.scene_id(*scene)});
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (owner_.goes_far_enough(Drag::Kind::scene, event)) {
            owner_.drag_.active = true;
            owner_.drag_.pointer = event.getEventRelativeTo(&owner_).getPosition();
            repaint();
        }
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (owner_.drag_.kind == Drag::Kind::scene && owner_.drag_.active) {
            owner_.finish_drag(event.getPosition());
        }
        owner_.end_drag();
        repaint();
    }

private:
    GridView& owner_;
    std::vector<parts::ScenePicture> seen_;
};

// ---- The view ---------------------------------------------------------------

GridView::GridView(GridModel& model, ClipModel& clips, SharedScroll& scroll)
    : model_(model), shared_(scroll), next_(model, clips)
{
    header_ = std::make_unique<Header>(*this, false);
    pinned_ = std::make_unique<Header>(*this, true);
    body_ = std::make_unique<Body>(*this);
    scenes_view_ = std::make_unique<Scenes>(*this);
    header_clip_.addAndMakeVisible(*header_);
    body_clip_.addAndMakeVisible(*body_);
    scene_clip_.addAndMakeVisible(*scenes_view_);
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &overview_, &header_clip_, &body_clip_, &scene_clip_, pinned_.get(), &next_}) {
        addAndMakeVisible(part);
    }
    overview_.setTitle("All tracks");
    overview_.on_click = [this](std::size_t track) { go_to(track); };
    overview_.on_drag = [this](std::size_t track) { centre(track); };
    next_.setTitle("Next");
    next_.on_message = [this](const std::string& message) { show_message(message); };

    grid_shown_.setTitle("Show Grid");
    timeline_shown_.setTitle("Show Timeline");
    for (const auto& [button, tip, timeline] :
         {std::tuple{&grid_shown_, "Shows the Grid: the clips to launch (Ctrl+T)", false},
          {&timeline_shown_, "Shows the Timeline: the clips along the time (Ctrl+T)", true}}) {
        button->setTooltip(tip);
        button->setMouseClickGrabsKeyboardFocus(false);
        button->setConnectedEdges(timeline ? juce::Button::ConnectedOnLeft
                                           : juce::Button::ConnectedOnRight);
        button->onClick = [this, timeline] {
            if (on_timeline) {
                on_timeline(timeline);
            }
        };
        addAndMakeVisible(button);
    }
    grid_shown_.setToggleState(true, juce::dontSendNotification);

    all_back_.setTitle("All back to Timeline");
    all_back_.setTooltip("Brings all tracks back from the Grid to their Timeline, on the next "
                         "boundary of the launch quantization");
    all_back_.onClick = [this] { model_.all_back_to_timeline(); };
    addChildComponent(all_back_);

    add_.setTooltip("Adds an Audio or MIDI Track, a Group or a Return");
    add_.setMouseClickGrabsKeyboardFocus(false);
    add_.onClick = [this] {
        juce::PopupMenu menu;
        add_track_items(menu);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&add_));
    };
    addAndMakeVisible(add_);
    add_scene_.setTitle("Add Scene");
    add_scene_.setTooltip("Adds a Scene under the others");
    add_scene_.setMouseClickGrabsKeyboardFocus(false);
    add_scene_.onClick = [this] { add_scene(); };
    addAndMakeVisible(add_scene_);

    returns_bar_.setTitle("Returns");
    vbar_.setTitle("Scenes");
    for (juce::ScrollBar* const bar : {&returns_bar_, &vbar_}) {
        bar->setAutoHide(false);
        bar->addListener(this);
        addChildComponent(bar);
    }

    setWantsKeyboardFocus(true);
    shared_.add(*this);
    sync_structure();
    startTimerHz(refreshes_per_second);
}

GridView::~GridView()
{
    stopTimer();
    shared_.remove(*this);
    returns_bar_.removeListener(this);
    vbar_.removeListener(this);
}

int GridView::view_width() const
{
    return plan_.tracks_width + 2 * layout::track_gap;
}

juce::Colour GridView::colour_of(const engine::Colour& colour)
{
    return {colour.red, colour.green, colour.blue};
}

juce::Rectangle<int> GridView::slot_bounds(std::size_t column, std::size_t scene) const
{
    return {columns_.x(column), layout::row_y(scene, sizes_.slot_height), columns_.width(column),
            sizes_.slot_height};
}

std::optional<juce::Rectangle<int>> GridView::bounds_of(Cell cell) const
{
    const auto column = column_of(cell.track);
    return column ? std::optional(slot_bounds(*column, cell.scene)) : std::nullopt;
}

std::vector<std::size_t> GridView::columns() const
{
    auto shown = model_.shown_tracks();
    std::erase_if(shown, [this](std::size_t track) { return model_.is_return(track); });
    shown.resize(std::min(shown.size(), tracks_.size()));
    return shown;
}

std::vector<std::size_t> GridView::returns() const
{
    std::vector<std::size_t> returns;
    for (std::size_t track = 0; track < model_.track_count(); ++track) {
        if (model_.is_return(track)) {
            returns.push_back(track);
        }
    }
    returns.resize(std::min(returns.size(), returns_));
    return returns;
}

std::optional<std::size_t> GridView::column_of(std::size_t track) const
{
    const auto shown = columns();
    const auto found = std::ranges::find(shown, track);
    return found == shown.end() ? std::nullopt
                                : std::optional(static_cast<std::size_t>(found - shown.begin()));
}

std::size_t GridView::scenes_shown() const
{
    return std::min(scenes_.size(), model_.scene_count());
}

std::optional<GridView::Cell> GridView::cell_at(juce::Point<int> point) const
{
    const auto track = track_at(point.x);
    const auto scene = layout::row_at(point.y, scenes_shown(), sizes_.slot_height);
    if (!track || !scene) {
        return std::nullopt;
    }
    return Cell{*track, *scene};
}

std::optional<std::size_t> GridView::track_at(int x) const
{
    const auto shown = columns();
    const auto column = columns_.at(x);
    return column && *column < shown.size() ? std::optional(shown[*column]) : std::nullopt;
}

std::optional<layout::ColumnPoint> GridView::track_point(juce::Point<int> point) const
{
    if (point.x >= pinned_->getX()) {
        for (const auto& place : pinned_->places()) {
            const auto bounds = place.bounds.translated(pinned_->getX(), 0);
            if (place.track && point.x < bounds.getRight() + layout::track_gap) {
                const int within = point.x - bounds.getX();
                const int quarter = bounds.getWidth() / 4;
                return layout::ColumnPoint{
                    *place.track, within < quarter ? layout::ColumnPart::left_edge
                                  : within >= bounds.getWidth() - quarter
                                      ? layout::ColumnPart::right_edge
                                      : layout::ColumnPart::middle};
            }
        }
        return std::nullopt;
    }
    const auto shown = columns();
    auto place = columns_.point(body_point(point).x);
    if (!place || place->column >= shown.size()) {
        return std::nullopt;
    }
    place->column = shown[place->column];
    return place;
}

std::optional<std::size_t> GridView::scene_at(int y) const
{
    return layout::row_at(y, scenes_shown(), sizes_.slot_height);
}

juce::Point<int> GridView::body_point(juce::Point<int> point) const
{
    // From this view's coordinates to the scrolled content's.
    return {point.x - body_clip_.getX() + scroll_x(), point.y - body_clip_.getY() + scroll_y_};
}

void GridView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    const auto scenes = juce::Rectangle<int>(plan_.scenes_x, layout::head_y, plan_.scenes_width,
                                             sizes_.head_height);
    parts::paint_shape(g, scenes.toFloat(), {.fill = look::panel}, 0.0f);
    g.setColour(parts::to_juce(look::muted));
    g.setFont(parts::font());
    if (large()) {
        g.setFont(parts::font(15.0F));
        g.drawText("Next Actions",
                   scenes.withY(scenes.getBottom() + sizes_.timeline_height)
                       .withHeight(sizes_.waiting_height)
                       .withTrimmedLeft(10),
                   juce::Justification::centredLeft, false);
        g.setFont(parts::font(16.0F));
    }
    g.drawText("Scenes", scenes.withTrimmedLeft(10), juce::Justification::centredLeft, false);
    if (sizes_.timeline_height > 0) {
        g.drawText("On the Timeline",
                   scenes.withY(scenes.getBottom())
                       .withHeight(sizes_.timeline_height)
                       .withTrimmedLeft(10),
                   juce::Justification::centredLeft, true);
    }
    g.setColour(parts::to_juce(look::line));
    g.fillRect(plan_.pinned_x - 7, layout::head_y, 1, getHeight() - layout::head_y);
    if (returns_bar_.isVisible()) {
        g.setColour(parts::to_juce(look::muted));
        g.drawText(juce::String(returns_ - plan_.returns_seen) + " more",
                   returns_bar_.getBounds().withX(returns_bar_.getRight()).withWidth(more_width)
                       .expanded(0, 6),
                   juce::Justification::centredRight, false);
    }
}

void GridView::show_layout(WindowLayout wanted)
{
    if (wanted == layout_) {
        return;
    }
    // The Scene at the top stays there.
    const int pitch = sizes_.slot_height + layout::gap;
    const auto top = static_cast<std::size_t>(scroll_y_ / pitch);
    layout_ = wanted;
    sizes_ = layout::sizes_for(large(), sizes_.timeline_height > 0);
    scroll_y_ = layout::row_y(top, sizes_.slot_height) - layout::gap;
    finish_rename(false);
    next_.show_large(large());
    if (crossfader_ != nullptr) {
        crossfader_->show_large(large());
    }
    update_layout();
    repaint();
}

void GridView::resized()
{
    update_layout();
}

void GridView::update_layout()
{
    plan_ = layout::grid_plan(getWidth(), returns_, sizes_);
    std::vector<bool> groups;
    for (const std::size_t track : columns()) {
        groups.push_back(model_.is_group(track));
    }
    columns_ = layout::TrackColumns(groups, plan_);

    const int half = (plan_.scenes_width - 2) / 2;
    grid_shown_.setBounds(plan_.scenes_x, layout::overview_y, half - 8, layout::overview_height);
    timeline_shown_.setBounds(grid_shown_.getRight(), layout::overview_y, half + 8,
                              layout::overview_height);
    // It takes its room from the strip of all tracks while it is there.
    const int all_back = all_back_.isVisible() ? BackButton::width_for(all_back_.getName()) : 0;
    all_back_.setBounds(plan_.tracks_x, layout::overview_y, all_back, layout::overview_height);
    const int overview_x = plan_.tracks_x + (all_back > 0 ? all_back + 6 : 0);
    overview_.setBounds(overview_x, layout::overview_y,
                        std::max(0, getWidth() - overview_x - button_width - 12),
                        layout::overview_height);
    add_.setBounds(getWidth() - button_width - 6, layout::overview_y, button_width,
                   layout::overview_height);
    add_scene_.setBounds(plan_.scenes_x + plan_.scenes_width - 30,
                         layout::head_y + sizes_.head_height / 2 - 12, 26, 24);

    const int body_y = sizes_.slots_y();
    const int head_bottom = layout::head_y + sizes_.head_height;
    const int body_h = std::max(0, getHeight() - body_y);
    const int pane_x = plan_.tracks_x - layout::track_gap;
    header_clip_.setBounds(pane_x, layout::head_y, view_width(), body_y - layout::head_y);
    body_clip_.setBounds(pane_x, body_y, view_width(), body_h);
    scene_clip_.setBounds(plan_.scenes_x, body_y, plan_.scenes_width, body_h);
    pinned_->setBounds(plan_.pinned_x, layout::head_y, plan_.pinned_width, sizes_.head_height);
    vbar_.setBounds(plan_.bar_x - 1, body_y + layout::gap, layout::scrollbar_width,
                    std::max(0, body_h - layout::gap));
    const bool more = plan_.returns_seen < returns_;
    returns_bar_.setVisible(more);
    returns_bar_.setBounds(plan_.pinned_x + plan_.pinned_column_x(0) - plan_.pinned_x, head_bottom + 9,
                           plan_.pinned_width - plan_.pinned_column - more_width,
                           layout::scrollbar_width);
    const int next_y = head_bottom + 6 + (more ? returns_bar_height : 0);
    int next_bottom = getHeight() - 2;
    if (crossfader_ != nullptr && crossfader_->isVisible()) {
        const int high = crossfader_->wanted_height();
        crossfader_->setBounds(plan_.pinned_x, next_bottom - high, plan_.pinned_width, high);
        next_bottom -= high + 4;
    }
    next_.setBounds(plan_.pinned_x, next_y, plan_.pinned_width, std::max(0, next_bottom - next_y));

    const int content_w = columns_.content_width();
    const int content_h = layout::content_height(scenes_.size(), sizes_.slot_height);
    header_->setSize(content_w, body_y - layout::head_y);
    body_->setSize(content_w, content_h);
    scenes_view_->setSize(plan_.scenes_width, content_h);
    const auto column_of_id = [this](engine::TrackId track) {
        return static_cast<std::size_t>(std::ranges::find(tracks_, track) - tracks_.begin());
    };
    for (const auto& [track, button] : stop_buttons_) {
        const std::size_t column = column_of_id(track);
        button->setBounds(columns_.x(column) + columns_.width(column) - stop_width, 0, stop_width,
                          sizes_.head_height);
    }
    for (const auto& [track, button] : back_buttons_) {
        const std::size_t column = column_of_id(track);
        button->setBounds(columns_.x(column), sizes_.head_height, columns_.width(column),
                          std::max(0, sizes_.timeline_height - layout::gap));
    }
    for (const auto& [group, button] : fold_buttons_) {
        button->setBounds(columns_.x(column_of_id(group)), 0, fold_width, sizes_.head_height);
    }

    scroll_y_ = layout::clamp_scroll(scroll_y_, content_h, body_h);
    shared_.set_x(layout::clamp_scroll(shared_.x(), content_w, view_width()));
    shared_.set_first_return(std::min(shared_.first_return(), returns_ - plan_.returns_seen));
    returns_bar_.setRangeLimits(0.0, static_cast<double>(returns_));
    vbar_.setRangeLimits(0.0, static_cast<double>(std::max(content_h, body_h)));
    vbar_.setVisible(content_h > body_h && !timeline_);
    apply_scroll();
}

void GridView::apply_scroll()
{
    const int view_w = view_width();
    // Whoever set the shared position, it is held to what the columns allow.
    const int clamped = layout::clamp_scroll(scroll_x(), columns_.content_width(), view_w);
    if (clamped != scroll_x()) {
        shared_.set_x(clamped); // comes back here
        return;
    }
    const int body_h = body_clip_.getHeight();
    header_->setTopLeftPosition(-scroll_x(), 0);
    body_->setTopLeftPosition(-scroll_x(), -scroll_y_);
    scenes_view_->setTopLeftPosition(0, -scroll_y_);
    returns_bar_.setCurrentRange(static_cast<double>(shared_.first_return()),
                                 static_cast<double>(plan_.returns_seen),
                                 juce::dontSendNotification);
    vbar_.setCurrentRange(scroll_y_, body_h, juce::dontSendNotification);
    if (editor_) {
        if (const auto bounds = rename_bounds()) {
            editor_->setBounds(*bounds);
        }
    }
    show_overview();
    repaint();
}

void GridView::add_crossfader(MixerModel& mixer, ModulationModel& modulation)
{
    crossfader_ = std::make_unique<CrossfadePanel>(mixer, modulation);
    crossfader_->setTitle("Cue and crossfader");
    crossfader_->on_message = [this](const std::string& message) { show_message(message); };
    crossfader_->show_large(large());
    addAndMakeVisible(*crossfader_);
    update_layout();
}

void GridView::show_crossfader(bool shown)
{
    if (crossfader_ != nullptr && crossfader_->isVisible() != shown) {
        crossfader_->setVisible(shown);
        update_layout();
    }
}

void GridView::show_timeline(bool shown)
{
    grid_shown_.setToggleState(!shown, juce::dontSendNotification);
    timeline_shown_.setToggleState(shown, juce::dontSendNotification);
    if (shown == timeline_) {
        return;
    }
    finish_rename(false);
    if (drag_.kind != Drag::Kind::clip) { // a clip can be taken along (TED-19)
        end_drag();
    }
    timeline_ = shown;
    // The keys go to the rows instead.
    setWantsKeyboardFocus(!shown);
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &header_clip_, &body_clip_, &scene_clip_, &add_scene_}) {
        part->setVisible(!shown);
    }
    update_layout();
    repaint();
}

void GridView::selected_back_to_timeline()
{
    for (const std::size_t track : model_.selected_tracks()) {
        if (model_.side(track).can_go_back()) {
            model_.back_to_timeline(track);
        }
    }
}

void GridView::leave_timeline()
{
    if (timeline_ && on_timeline) {
        on_timeline(false);
    }
}

juce::Rectangle<int> GridView::timeline_area() const
{
    return {0, layout::head_y, plan_.pinned_x - 7, std::max(0, getHeight() - layout::head_y)};
}

void GridView::show_overview()
{
    std::vector<GridOverview::Track> tracks;
    for (std::size_t n = 0; n < model_.track_count() && !model_.is_return(n); ++n) {
        tracks.push_back({.name = utf8(model_.track_name(n)),
                          .colour = colour_or(model_.track_colour(n), parts::to_juce(look::muted)),
                          .group = model_.is_group(n),
                          .plays = model_.track_plays(n),
                          .waits = model_.track_waits(n),
                          .muted = model_.is_muted(n),
                          .clips = is_over && is_over(n)});
    }
    GridOverview::Span in_sight;
    const auto shown = columns();
    if (const auto span = columns_.in_sight(scroll_x(), view_width());
        span && span->last < shown.size()
        && (span->first > 0 || span->last + 1 < shown.size())) {
        // What is folded away counts with its Group.
        const std::size_t end =
            span->last + 1 < shown.size() ? shown[span->last + 1] : tracks.size();
        in_sight.emplace(shown[span->first], end - 1);
    }
    if (timeline_ && rows_in_sight) {
        in_sight = rows_in_sight();
    }
    overview_.show(std::move(tracks), in_sight);
}

void GridView::go_to(engine::TrackId track)
{
    if (track == engine::main_track) {
        finish_rename(false);
        end_drag();
        model_.select_main();
        edited();
    } else if (const auto position = model_.track_position(track)) {
        go_to(*position);
    }
}

void GridView::go_to(engine::SceneId scene)
{
    if (const auto position = model_.scene_position(scene)) {
        leave_timeline();
        finish_rename(false);
        end_drag();
        model_.select_scene(*position);
        edited();
        reveal_scene(*position);
    }
}

void GridView::go_to(engine::TrackId track, engine::ClipId clip)
{
    const auto position = model_.track_position(track);
    const auto scene = position ? model_.scene_of(*position, clip) : std::nullopt;
    if (scene) {
        leave_timeline();
        go_to(*position); // which unfolds the Groups
        model_.select_slot(*position, *scene);
        edited();
        reveal_scene(*scene);
    } else if (position) {
        go_to(*position); // it is on the Timeline
    }
}

void GridView::go_to(std::size_t track)
{
    if (track >= model_.track_count()) {
        return; // it has just gone
    }
    finish_rename(false);
    end_drag();
    for (const std::size_t group : model_.groups_over(track)) {
        if (group != track && model_.is_folded(group)) {
            model_.fold(group, false);
        }
    }
    model_.select_track(track);
    edited();
    reveal_track(track);
}

void GridView::centre(std::size_t track)
{
    if (timeline_ && show_row) {
        show_row(track);
        return;
    }
    // A track that is folded away is where its Group is.
    std::optional<std::size_t> column;
    const auto shown = columns();
    for (std::size_t n = 0; n < shown.size() && shown[n] <= track; ++n) {
        column = n;
    }
    if (column) {
        const int middle = columns_.x(*column) + columns_.width(*column) / 2;
        shared_.set_x(layout::clamp_scroll(middle - view_width() / 2, columns_.content_width(),
                                           view_width()));
    }
}

void GridView::scroll_moved()
{
    apply_scroll();
}

void GridView::scrollBarMoved(juce::ScrollBar* bar, double new_start)
{
    if (bar == &returns_bar_) {
        shared_.set_first_return(
            std::min(static_cast<std::size_t>(std::lround(std::max(new_start, 0.0))),
                     returns_ - plan_.returns_seen));
    } else {
        scroll_y_ = layout::clamp_scroll(static_cast<int>(new_start),
                                          layout::content_height(scenes_.size(), sizes_.slot_height),
                                          body_clip_.getHeight());
        apply_scroll();
    }
}

void GridView::mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    constexpr float pixels_per_wheel_unit = 120.0f;
    const bool sideways = event.mods.isShiftDown() || std::abs(wheel.deltaX) > std::abs(wheel.deltaY);
    const float delta = sideways && wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY;
    const int step = static_cast<int>(std::lround(-delta * pixels_per_wheel_unit));
    if (sideways) {
        shared_.set_x(layout::clamp_scroll(scroll_x() + step, columns_.content_width(),
                                            view_width()));
    } else {
        scroll_y_ = layout::clamp_scroll(scroll_y_ + step,
                                         layout::content_height(scenes_.size(), sizes_.slot_height),
                                          body_clip_.getHeight());
        apply_scroll();
    }
}

void GridView::reveal_track(std::size_t track)
{
    if (model_.is_return(track)) {
        const auto all = returns();
        const auto place =
            static_cast<std::size_t>(std::ranges::find(all, track) - all.begin());
        const std::size_t first = shared_.first_return();
        if (place < first) {
            shared_.set_first_return(place);
        } else if (place < all.size() && place >= first + plan_.returns_seen) {
            shared_.set_first_return(place + 1 - plan_.returns_seen);
        }
        return;
    }
    const auto column = column_of(track);
    if (!column) {
        return; // it is in a folded Group
    }
    const int x = columns_.x(*column);
    shared_.set_x(layout::clamp_scroll(
        layout::scroll_to_reveal(scroll_x(), view_width(), x - layout::track_gap,
                                 x + columns_.width(*column) + layout::track_gap),
        columns_.content_width(), view_width()));
}

void GridView::reveal_scene(std::size_t scene)
{
    scroll_y_ = layout::clamp_scroll(
        layout::scroll_to_reveal(scroll_y_, body_clip_.getHeight(),
                                 layout::row_y(scene, sizes_.slot_height),
                                 layout::row_y(scene + 1, sizes_.slot_height)),
        layout::content_height(scenes_.size(), sizes_.slot_height), body_clip_.getHeight());
    apply_scroll();
}

std::unique_ptr<GridView::FoldButton> GridView::take_fold_button(engine::TrackId group)
{
    const auto old =
        std::ranges::find(fold_buttons_, group, &decltype(fold_buttons_)::value_type::first);
    if (old != fold_buttons_.end()) {
        return std::move(old->second);
    }
    auto button = std::make_unique<FoldButton>();
    keep_focus_away(*button);
    button->onClick = [this, group] { toggle_fold(group); };
    header_->addAndMakeVisible(*button);
    return button;
}

void GridView::toggle_fold(engine::TrackId group)
{
    finish_rename(false);
    end_drag();
    if (const auto position = model_.track_position(group)) {
        model_.fold(*position, !model_.is_folded(*position));
        edited();
        reveal_track(*position);
    }
}

void GridView::name_buttons()
{
    // What a screen reader says of them follows the track's name.
    for (const auto& [id, button] : stop_buttons_) {
        if (const auto track = model_.track_position(id)) {
            button->show(utf8(model_.track_name(*track)), model_.is_track_selected(*track));
        }
    }
    for (const auto& [id, button] : back_buttons_) {
        if (const auto track = model_.track_position(id)) {
            button->show(utf8(model_.track_name(*track)), model_.side(*track), large());
        }
    }
    if (const bool any = model_.any_can_go_back(); any != all_back_.isVisible()) {
        all_back_.setVisible(any);
        update_layout();
    }
    for (const auto& [id, button] : fold_buttons_) {
        if (const auto track = model_.track_position(id)) {
            button->show(utf8(model_.track_name(*track)), model_.is_folded(*track),
                         model_.is_track_selected(*track));
        }
    }
}

void GridView::sync_structure()
{
    std::vector<engine::TrackId> tracks;
    for (const std::size_t track : model_.shown_tracks()) {
        if (!model_.is_return(track)) { // those stand apart from them (UI-71)
            tracks.push_back(model_.track_id(track));
        }
    }
    std::size_t returns = 0;
    for (std::size_t track = 0; track < model_.track_count(); ++track) {
        returns += model_.is_return(track) ? 1U : 0U;
    }
    const auto scenes = model_.scene_ids();
    // The line for the Timeline comes and goes with what is on that.
    const auto sizes = layout::sizes_for(large(), model_.uses_timeline());
    const bool same_sizes = std::exchange(sizes_, sizes) == sizes;
    if (tracks == tracks_ && scenes == scenes_ && returns == returns_) {
        if (!same_sizes) {
            update_layout();
        }
        return;
    }
    model_.select_shown();
    // The buttons stay with their tracks; new columns get theirs, gone ones lose them.
    std::vector<std::pair<engine::TrackId, std::unique_ptr<FoldButton>>> folds;
    std::vector<std::pair<engine::TrackId, std::unique_ptr<TrackStop>>> buttons;
    std::erase_if(back_buttons_, [&tracks](const auto& one) {
        return std::ranges::find(tracks, one.first) == tracks.end();
    });
    for (const engine::TrackId id : tracks) {
        const std::size_t track = model_.track_position(id).value();
        const bool group = model_.is_group(track);
        if (group) {
            folds.emplace_back(id, take_fold_button(id));
        } else if (std::ranges::find(back_buttons_, id, &decltype(back_buttons_)::value_type::first)
                   == back_buttons_.end()) {
            auto back = std::make_unique<BackButton>("Back");
            back->onClick = [this, id] {
                if (const auto position = model_.track_position(id)) {
                    model_.back_to_timeline(*position);
                }
            };
            header_->addChildComponent(*back);
            back_buttons_.emplace_back(id, std::move(back));
        }
        const auto old = std::ranges::find(stop_buttons_, id, &decltype(stop_buttons_)::value_type::first);
        if (old != stop_buttons_.end()) {
            buttons.push_back(std::move(*old));
            continue;
        }
        auto button = std::make_unique<TrackStop>();
        button->setTooltip(group ? "Stops the clips of this Group's tracks"
                                 : "Stops this track's clip");
        keep_focus_away(*button);
        // By id, so it stops the track it was made for whatever has moved.
        button->onClick = [this, id] {
            if (const auto position = model_.track_position(id)) {
                model_.stop(*position);
            }
        };
        header_->addAndMakeVisible(*button);
        buttons.emplace_back(id, std::move(button));
    }
    stop_buttons_ = std::move(buttons);
    fold_buttons_ = std::move(folds);
    tracks_ = tracks;
    scenes_ = scenes;
    returns_ = returns;

    // Whatever was in progress about a track or Scene that is gone ends.
    const bool lost_drag =
        (drag_.kind == Drag::Kind::clip
         && (!model_.track_position(drag_.track) || !model_.scene_position(drag_.scene)))
        || (drag_.kind == Drag::Kind::track && !model_.track_position(drag_.track))
        || (drag_.kind == Drag::Kind::scene && !model_.scene_position(drag_.scene));
    if (lost_drag) {
        drag_ = {};
    }
    if (editor_ && !rename_bounds()) {
        finish_rename(false);
    }
    update_layout();
}

void GridView::edited()
{
    sync_structure();
    name_buttons();
    repaint();
}

void GridView::timerCallback()
{
    sync_structure();
    name_buttons();
    drag_scroll();
    repaint_changed();
}

std::vector<GridView::SeenSlot> GridView::visible_slots() const
{
    using Kind = GridModel::Selection::Kind;
    std::vector<SeenSlot> seen;
    const auto sight = body_->getLocalArea(&body_clip_, body_clip_.getLocalBounds());
    const auto selection = model_.selection();
    const bool slot_selected = selection.kind == Kind::clip || selection.kind == Kind::empty_slot;
    const auto several = model_.selected_slots();
    const auto columns = this->columns();
    for (std::size_t column = 0; column < columns.size(); ++column) {
        for (std::size_t scene = 0; scene < scenes_shown(); ++scene) {
            const auto bounds = slot_bounds(column, scene);
            if (!bounds.intersects(sight)) {
                continue;
            }
            SeenSlot one{bounds, model_.is_group(columns[column]),
                         model_.slot(columns[column], scene),
                         (slot_selected && selection.track == columns[column]
                          && selection.scene == scene)
                             || std::ranges::binary_search(
                                 several, GridModel::SlotPlace{columns[column], scene})};
            one.mappable = maps();
            if (one.mappable) {
                one.pad = controllers_->pad_of(
                    {model_.track_id(columns[column]), model_.scene_id(scene)});
            }
            // Its bar moves by whole pixels.
            one.slot.progress = in_whole_pixels(one.slot.progress, bounds.getWidth());
            seen.push_back(std::move(one));
        }
    }
    return seen;
}

void GridView::repaint_changed()
{
    // Once a second all the same, should anything have been missed here.
    const bool all = drag_.active || ++ticks_ % refreshes_per_second == 0;
    header_->repaint_changed(all);
    pinned_->repaint_changed(all);
    scenes_view_->repaint_changed(all);
    auto slots = visible_slots();
    if (all || slots.size() != seen_slots_.size()) {
        body_->repaint();
    } else {
        for (std::size_t n = 0; n < slots.size(); ++n) {
            if (slots[n] != seen_slots_[n]) {
                body_->repaint(slots[n].bounds.getUnion(seen_slots_[n].bounds)
                                   .expanded(layout::gap));
            }
        }
    }
    seen_slots_ = std::move(slots);
    if (ticks_ % (refreshes_per_second / slow_refreshes) == 0) {
        show_overview();
        next_.show_state();
        if (crossfader_ != nullptr && crossfader_->isVisible()) {
            crossfader_->show_state();
            if (crossfader_->getHeight() != crossfader_->wanted_height()) {
                update_layout(); // a cue output came or went
            }
        }
    }
}

void GridView::drag_scroll()
{
    if (!drag_.active || drag_.away || timeline_) {
        return;
    }
    const auto local = drag_.pointer - body_clip_.getPosition();
    const bool clips = drag_.kind == Drag::Kind::clip || drag_.kind == Drag::Kind::from_timeline;
    if (drag_.kind == Drag::Kind::track || clips) {
        const int step = layout::edge_scroll_step(local.x, body_clip_.getWidth());
        if (step != 0) {
            shared_.set_x(layout::clamp_scroll(scroll_x() + step, columns_.content_width(),
                                                view_width()));
        }
    }
    if (drag_.kind == Drag::Kind::scene || clips) {
        const int step = layout::edge_scroll_step(local.y, body_clip_.getHeight());
        if (step != 0) {
            scroll_y_ = layout::clamp_scroll(scroll_y_ + step,
                                         layout::content_height(scenes_.size(), sizes_.slot_height),
                                              body_clip_.getHeight());
            apply_scroll();
        }
    }
}

// ---- Dragging ----------------------------------------------------------------

bool GridView::goes_far_enough(Drag::Kind kind, const juce::MouseEvent& event) const
{
    return drag_.kind == kind
           && (drag_.active || event.getDistanceFromDragStart() >= drag_threshold);
}

void GridView::end_drag()
{
    drag_ = {};
}

void GridView::finish_drag(juce::Point<int> point)
{
    // `point` is in the source's own (scrolled) coordinates. Ids are looked up
    // now, so a Grid that changed during the drag gives nothing worse than no move.
    const Drag drag = drag_;
    drag_ = {};
    switch (drag.kind) {
    case Drag::Kind::track: {
        const auto from = model_.track_position(drag.track);
        if (from) {
            model_.drop_track(*from, track_point(drag.pointer));
            if (const auto to = model_.track_position(drag.track)) {
                reveal_track(*to);
            }
        }
        break;
    }
    case Drag::Kind::scene: {
        const auto from = model_.scene_position(drag.scene);
        const std::size_t to = layout::row_drop_index(point.y, scenes_shown(), sizes_.slot_height);
        if (from && *from != to) {
            model_.move_scene(*from, to);
            tell_remark();
            reveal_scene(to);
        }
        break;
    }
    case Drag::Kind::clip: {
        const auto track = model_.track_position(drag.track);
        const auto scene = model_.scene_position(drag.scene);
        const auto target = cell_at(point);
        if (!track || !scene || !target || (target->track == *track && target->scene == *scene)) {
            break;
        }
        const std::string problem =
            model_.carry_slots({*track, *scene}, {target->track, target->scene}, drag.copy);
        show_message(problem.empty() ? model_.take_remark() : problem);
        break;
    }
    case Drag::Kind::from_timeline: // carry() does it
    case Drag::Kind::none:
        break;
    }
    edited();
}

std::optional<bool> GridView::switch_at(juce::Point<int> screen) const
{
    const auto at = getLocalPoint(nullptr, screen);
    if (grid_shown_.getBounds().contains(at)) {
        return false;
    }
    return timeline_shown_.getBounds().contains(at) ? std::optional(true) : std::nullopt;
}

void GridView::carry(Carry what, juce::Point<int> screen, const CopiedClips& clips)
{
    const auto at = getLocalPoint(nullptr, screen);
    if (what == Carry::over && !clips.rows.empty()) {
        if (drag_.kind != Drag::Kind::from_timeline) {
            drag_ = Drag::started(Drag::Kind::from_timeline, {}, {});
            drag_.clips = clips;
            drag_.active = true;
        }
        drag_.pointer = at;
        repaint();
        return;
    }
    if (drag_.kind != Drag::Kind::from_timeline) {
        return;
    }
    end_drag();
    if (what == Carry::drop && body_clip_.getBounds().contains(at)) {
        if (const auto cell = cell_at(body_point(at)); cell && !model_.is_group(cell->track)) {
            show_message(model_.put_clips(clips, cell->track, cell->scene));
        }
    }
    edited();
}

// ---- Menus ---------------------------------------------------------------------

void GridView::add_track_items(juce::PopupMenu& menu)
{
    juce::Component::SafePointer<GridView> self(this);
    menu.addItem("Add Audio Track", [self] {
        if (self != nullptr && !self->model_.held_back()) {
            const auto position = self->model_.add_audio_track();
            self->model_.select_track(position);
            self->edited();
            self->reveal_track(position);
        }
    });
    menu.addItem("Add MIDI Track", [self] {
        if (self != nullptr && !self->model_.held_back()) {
            const auto position = self->model_.add_midi_track();
            self->model_.select_track(position);
            self->edited();
            self->reveal_track(position);
        }
    });
    menu.addItem("Add Group", [self] {
        if (self != nullptr && !self->model_.held_back()) {
            const auto position = self->model_.add_group();
            self->model_.select_track(position);
            self->edited();
            self->reveal_track(position);
        }
    });
    menu.addItem("Add Return", [self] {
        if (self != nullptr && !self->model_.held_back()) {
            const auto position = self->model_.add_return();
            self->model_.select_track(position);
            self->edited();
            self->reveal_track(position);
        }
    });
}

void GridView::add_scene()
{
    if (model_.held_back()) {
        return;
    }
    const auto position = model_.add_scene();
    model_.select_scene(position);
    edited();
    reveal_scene(position);
}

void GridView::add_menu_items(juce::PopupMenu& menu)
{
    add_track_items(menu);
    juce::Component::SafePointer<GridView> self(this);
    menu.addItem("Add Scene", [self] {
        if (self != nullptr) {
            self->add_scene();
        }
    });
    menu.addItem("Capture playing clips", model_.any_clip_plays(), false, [self] {
        if (self != nullptr) {
            if (const auto position = self->model_.capture_playing_clips()) {
                self->model_.select_scene(*position);
                self->edited();
                self->reveal_scene(*position);
            }
        }
    });
    // Missing media (AUD-50): link it, or search for it.
    if (add_media_items) {
        add_media_items(menu);
    }
}

void GridView::add_freezing(juce::PopupMenu& menu)
{
    if (freezing_ == nullptr) {
        return;
    }
    menu.addSeparator();
    const auto tracks = model_.selected_track_ids();
    juce::Component::SafePointer<GridView> self(this);
    using Action = std::string (FreezeModel::*)(const std::vector<engine::TrackId>&);
    const auto act = [self, tracks](Action action) {
        return [self, tracks, action] {
            if (self != nullptr) {
                self->show_message((self->freezing_->*action)(tracks));
            }
        };
    };
    if (freezing_->busy()) {
        menu.addItem(utf8("Cancel " + freezing_->progress_words()), [self] {
            if (self != nullptr) {
                self->freezing_->cancel();
                self->show_message("Cancelled. Nothing was changed.");
            }
        });
    } else {
        menu.addItem("Freeze", freezing_->can_freeze(tracks), false, act(&FreezeModel::freeze));
    }
    if (freezing_->can_unfreeze(tracks)) {
        menu.addItem("Unfreeze", act(&FreezeModel::unfreeze));
        menu.addItem("Freeze again", !freezing_->busy(), false, act(&FreezeModel::freeze_again));
    }
    menu.addItem("Bounce...", on_bounce != nullptr, false, [self] {
        if (self != nullptr) {
            self->on_bounce(std::nullopt);
        }
    });
    menu.addSeparator();
}

void GridView::show_selection_menu()
{
    juce::PopupMenu menu;
    populate_menu(menu);
    auto options = juce::PopupMenu::Options().withTargetComponent(this);
    if (isMouseButtonDown(true)) {
        options = options.withMousePosition();
    } else if (const auto part = selected_part()) { // a key opened it
        options = options.withTargetScreenArea(localAreaToGlobal(part->bounds));
    }
    menu.showMenuAsync(options);
}

// What can be done with all the clips that are selected.
void GridView::add_items_of_several(juce::PopupMenu& menu)
{
    juce::Component::SafePointer<GridView> self(this);
    const auto with_model = [self](auto action) {
        return [self, action] {
            if (self != nullptr) {
                action(self->model_);
                self->edited();
            }
        };
    };
    add_colour_menu(menu, std::nullopt, [with_model](auto colour) {
        with_model([colour](GridModel& model) { model.set_selected_colour(colour); })();
    });
    juce::PopupMenu modes;
    for (const engine::LaunchMode mode : launch_mode_choices) {
        modes.addItem(juce::String(launch_mode_name(mode)), with_model([mode](GridModel& model) {
                          model.set_selected_launch_mode(mode);
                      }));
    }
    menu.addSubMenu("Launch mode", modes);
    juce::PopupMenu quantization;
    const auto add = [&](const juce::String& name, std::optional<engine::LaunchQuantization> choice) {
        quantization.addItem(name, with_model([choice](GridModel& model) {
                                 model.set_selected_launch_quantization(choice);
                             }));
    };
    add("Global (" + launch_quantization_name(model_.launch_quantization()) + ")", std::nullopt);
    for (const engine::LaunchQuantization choice : launch_quantization_choices()) {
        add(launch_quantization_name(choice), choice);
    }
    menu.addSubMenu("Launch quantization", quantization);
    const auto with_view = [self](void (GridView::*action)()) {
        return [self, action] {
            if (self != nullptr) {
                (self.getComponent()->*action)();
            }
        };
    };
    menu.addItem("Duplicate clips", with_view(&GridView::duplicate_selected));
    menu.addItem("Delete clips", with_view(&GridView::delete_selected));
}

void GridView::populate_menu(juce::PopupMenu& menu)
{
    using Kind = GridModel::Selection::Kind;
    juce::Component::SafePointer<GridView> self(this);
    const auto selected = model_.selection();

    // Each action looks its target up by id when it runs.
    const auto with_track = [self](engine::TrackId id, auto action) {
        return [self, id, action] {
            if (self == nullptr) {
                return;
            }
            if (const auto position = self->model_.track_position(id)) {
                action(*self, *position);
                self->edited();
            }
        };
    };
    const auto with_scene = [self](engine::SceneId id, auto action) {
        return [self, id, action] {
            if (self == nullptr) {
                return;
            }
            if (const auto position = self->model_.scene_position(id)) {
                action(*self, *position);
                self->edited();
            }
        };
    };
    const auto with_slot = [self](engine::TrackId track, engine::SceneId scene, auto action) {
        return [self, track, scene, action] {
            if (self == nullptr) {
                return;
            }
            const auto t = self->model_.track_position(track);
            const auto s = self->model_.scene_position(scene);
            if (t && s) {
                action(*self, Cell{*t, *s});
                self->edited();
            }
        };
    };

    switch (selected.kind) {
    case Kind::none:
        break;
    case Kind::main:
        menu.addItem("Clear sound", [self] {
            if (self != nullptr) {
                self->clear_sound_of_selected();
            }
        });
        break;
    case Kind::track: {
        const auto with_selection = [self](void (GridView::*action)()) {
            return [self, action] {
                if (self != nullptr) {
                    (self.getComponent()->*action)();
                }
            };
        };
        menu.addItem("Clear sound", with_selection(&GridView::clear_sound_of_selected));
        const auto picked = model_.selected_tracks();
        menu.addItem("Back to Timeline",
                     std::ranges::any_of(picked, [this](std::size_t track) {
                         return model_.side(track).can_go_back();
                     }),
                     false, with_selection(&GridView::selected_back_to_timeline));
        menu.addSeparator();
        menu.addItem("Group tracks", model_.can_group(), false,
                     with_selection(&GridView::group_selected));
        menu.addItem("Ungroup tracks", model_.can_ungroup(), false,
                     with_selection(&GridView::ungroup_selected));
        add_freezing(menu);
        if (const auto group = selected.track;
            model_.is_group(group) && model_.selected_tracks().size() == 1) {
            menu.addItem(model_.is_folded(group) ? "Unfold Group" : "Fold Group",
                         [self, id = model_.track_id(group)] {
                             if (self != nullptr) {
                                 self->toggle_fold(id);
                             }
                         });
        }
        menu.addSeparator();
        if (model_.selected_tracks().size() > 1) {
            add_colour_menu(menu, model_.track_colour(selected.track), [self](auto colour) {
                if (self != nullptr) {
                    self->model_.set_selected_colour(colour);
                    self->edited();
                }
            });
            menu.addItem("Duplicate tracks", with_selection(&GridView::duplicate_selected));
            menu.addItem("Delete tracks", with_selection(&GridView::delete_selected));
            break;
        }
        const engine::TrackId id = model_.track_id(selected.track);
        menu.addItem("Rename track...", [self, id] {
            if (self != nullptr) {
                self->begin_rename({RenameTarget::Kind::track, id, {}});
            }
        });
        add_colour_menu(menu, model_.track_colour(selected.track), [with_track, id](auto colour) {
            with_track(id, [colour](GridView& view, std::size_t track) {
                view.model_.set_track_colour(track, colour);
            })();
        });
        menu.addItem("Move left", model_.can_move_left(selected.track), false,
                     with_track(id, [](GridView& view, std::size_t track) {
                         view.reveal_track(view.model_.move_track_left(track));
                     }));
        menu.addItem("Move right", model_.can_move_right(selected.track), false,
                     with_track(id, [](GridView& view, std::size_t track) {
                         view.reveal_track(view.model_.move_track_right(track));
                     }));
        menu.addItem("Duplicate track", with_track(id, [](GridView& view, std::size_t track) {
                         if (view.model_.held_back()) {
                             return;
                         }
                         const auto copy = view.model_.duplicate_track(track);
                         view.model_.select_track(copy);
                         view.edited();
                         view.reveal_track(copy);
                     }));
        menu.addItem("Delete track", with_track(id, [](GridView& view, std::size_t track) {
                         if (view.model_.held_back()) {
                             return;
                         }
                         const std::string refused = view.model_.remove_track(track);
                         if (!refused.empty()) {
                             view.show_message(refused);
                             return;
                         }
                         view.model_.clear_selection();
                     }));
        break;
    }
    case Kind::scene: {
        const engine::SceneId id = model_.scene_id(selected.scene);
        menu.addItem("Launch Scene", with_scene(id, [](GridView& view, std::size_t scene) {
                         view.model_.launch_scene(scene);
                         view.reveal_selected_scene();
                     }));
        if (model_.scene_pending(selected.scene)) {
            menu.addItem("Cancel launch", with_scene(id, [](GridView& view, std::size_t scene) {
                             view.model_.cancel_scene_launch(scene);
                         }));
        }
        if (model_.can_record_scene()) {
            menu.addItem("Record Scene", with_scene(id, [](GridView& view, std::size_t) {
                             view.record_selected_scene();
                         }));
        }
        menu.addItem("Rename Scene...", [self, id] {
            if (self != nullptr) {
                self->begin_rename({RenameTarget::Kind::scene, {}, id});
            }
        });
        add_colour_menu(menu, model_.scene_colour(selected.scene), [with_scene, id](auto colour) {
            with_scene(id, [colour](GridView& view, std::size_t scene) {
                view.model_.set_scene_colour(scene, colour);
            })();
        });
        menu.addItem("Move up", selected.scene > 0, false,
                     with_scene(id, [](GridView& view, std::size_t scene) {
                         view.model_.move_scene(scene, scene - 1);
                         view.tell_remark();
                         view.reveal_scene(scene - 1);
                     }));
        menu.addItem("Move down", selected.scene + 1 < scenes_shown(), false,
                     with_scene(id, [](GridView& view, std::size_t scene) {
                         view.model_.move_scene(scene, scene + 1);
                         view.tell_remark();
                         view.reveal_scene(scene + 1);
                     }));
        menu.addItem("Duplicate Scene", with_scene(id, [](GridView& view, std::size_t scene) {
                         if (view.model_.held_back()) {
                             return;
                         }
                         const auto copy = view.model_.duplicate_scene(scene);
                         view.model_.select_scene(copy);
                         view.edited();
                         view.reveal_scene(copy);
                     }));
        menu.addItem("Delete Scene", with_scene(id, [](GridView& view, std::size_t scene) {
                         if (view.model_.held_back()) {
                             return;
                         }
                         view.model_.remove_scene(scene);
                         view.tell_remark();
                         view.model_.clear_selection();
                     }));
        break;
    }
    case Kind::clip:
    case Kind::empty_slot: {
        const engine::TrackId track = model_.track_id(selected.track);
        const engine::SceneId scene = model_.scene_id(selected.scene);
        const bool filled = selected.kind == Kind::clip;
        const bool midi = model_.is_midi_track(selected.track);
        if (model_.selected_slots().size() > 1) {
            add_items_of_several(menu);
            break;
        }
        const auto add_launch = [&] {
            menu.addItem("Launch", with_slot(track, scene, [](GridView& view, Cell cell) {
                             view.model_.launch(cell.track, cell.scene);
                         }));
            if (model_.slot(selected.track, selected.scene).pending) {
                menu.addItem("Cancel launch", with_slot(track, scene, [](GridView& view, Cell cell) {
                                 view.model_.cancel_launch(cell.track);
                             }));
            }
        };
        if (filled) {
            add_launch();
            if (const auto adds = model_.slot(selected.track, selected.scene).adds_notes) {
                menu.addItem("Add notes", true, *adds, with_slot(track, scene, [](GridView& view, Cell cell) {
                                 view.model_.press_add_notes(cell.track, cell.scene);
                             }));
            }
            menu.addItem("Rename clip...", [self, track, scene] {
                if (self != nullptr) {
                    self->begin_rename({RenameTarget::Kind::clip, track, scene});
                }
            });
            add_colour_menu(menu, model_.slot(selected.track, selected.scene).colour
                                       == model_.track_colour(selected.track)
                                       ? std::nullopt
                                       : model_.slot(selected.track, selected.scene).colour,
                            [with_slot, track, scene](auto colour) {
                                with_slot(track, scene, [colour](GridView& view, Cell cell) {
                                    view.model_.set_clip_colour(cell.track, cell.scene, colour);
                                })();
                            });
            juce::PopupMenu modes;
            for (const engine::LaunchMode mode : launch_mode_choices) {
                modes.addItem(juce::String(launch_mode_name(mode)), true,
                              model_.slot(selected.track, selected.scene).launch_mode == mode,
                              with_slot(track, scene, [mode](GridView& view, Cell cell) {
                                  view.model_.set_clip_launch_mode(cell.track, cell.scene, mode);
                              }));
            }
            menu.addSubMenu("Launch mode", modes);
            // The clip's own launch quantization, or Global (TR-11).
            const auto own = model_.clip_launch_quantization(selected.track, selected.scene);
            juce::PopupMenu quantization;
            const std::string global =
                "Global (" + launch_quantization_name(model_.launch_quantization()) + ")";
            quantization.addItem(juce::String(global), true, !own.has_value(),
                                 with_slot(track, scene, [](GridView& view, Cell cell) {
                                     view.model_.set_clip_launch_quantization(cell.track, cell.scene,
                                                                              std::nullopt);
                                 }));
            for (const engine::LaunchQuantization choice : launch_quantization_choices()) {
                quantization.addItem(launch_quantization_name(choice), true, own == choice,
                                     with_slot(track, scene, [choice](GridView& view, Cell cell) {
                                         view.model_.set_clip_launch_quantization(
                                             cell.track, cell.scene, choice);
                                     }));
            }
            menu.addSubMenu("Launch quantization", quantization);
            if (const auto slot = model_.slot(selected.track, selected.scene);
                slot.offline && link_file) {
                const std::filesystem::path file = slot.offline_file;
                menu.addItem("Link the missing file...", [self, file] {
                    if (self != nullptr && self->link_file) {
                        self->link_file(file);
                    }
                });
            }
            menu.addItem("Duplicate clip", with_slot(track, scene, [](GridView& view, Cell) {
                             view.duplicate_selected();
                         }));
            menu.addItem("Bounce...", on_bounce != nullptr, false,
                         with_slot(track, scene, [](GridView& view, Cell cell) {
                             view.on_bounce(view.model_.clip_in(cell.track, cell.scene));
                         }));
            menu.addItem("Delete clip", with_slot(track, scene, [](GridView& view, Cell cell) {
                             view.model_.remove_clip(cell.track, cell.scene);
                         }));
            menu.addSeparator();
        }
        if (model_.is_group(selected.track)) {
            // It has no clips (GRP-3), but launches those of its tracks (GRP-6).
            add_launch();
            break;
        }
        using Record = GridModel::SlotView::Record;
        const Record record = model_.slot(selected.track, selected.scene).record;
        if (!filled && record != Record::no) {
            menu.addItem(record == Record::can     ? "Record"
                         : record == Record::waits ? "Cancel recording"
                                                   : "End recording",
                         with_slot(track, scene, [](GridView& view, Cell cell) {
                             view.model_.press_record(cell.track, cell.scene);
                             view.tell_remark();
                         }));
            if (const auto stops = model_.then_stops(selected.track, selected.scene)) {
                menu.addItem("Then stop", true, *stops,
                             with_slot(track, scene, [stops](GridView& view, Cell cell) {
                                 view.model_.set_then_stops(cell.track, cell.scene, !*stops);
                             }));
            }
            menu.addSeparator();
        }
        if (!filled) {
            const bool marked = model_.has_stop_mark(selected.track, selected.scene);
            menu.addItem("Stop mark", true, marked,
                         with_slot(track, scene, [marked](GridView& view, Cell cell) {
                             view.model_.set_stop_mark(cell.track, cell.scene, !marked);
                         }));
        }
        if (midi) {
            // Not on a filled Slot, where it would replace the clip.
            if (!filled) {
                menu.addItem("New MIDI clip", with_slot(track, scene, [](GridView& view, Cell cell) {
                                 view.make_midi_clip(cell);
                             }));
            }
            menu.addItem("Import MIDI file...", with_slot(track, scene, [](GridView& view, Cell cell) {
                             view.choose_file(cell);
                         }));
        } else {
            menu.addItem("Import audio file...", with_slot(track, scene, [](GridView& view, Cell cell) {
                             view.choose_file(cell);
                         }));
        }
        break;
    }
    }
    if (selected.kind != Kind::none) {
        menu.addSeparator();
    }
    add_menu_items(menu);
}

// ---- Shortcuts' actions ---------------------------------------------------------

void GridView::delete_selected()
{
    finish_rename(false);
    end_drag();
    if (model_.selection().kind == GridModel::Selection::Kind::track) {
        if (const std::string why = model_.why_tracks_stay(model_.selected_track_ids());
            !why.empty()) {
            show_message(why);
            return;
        }
    }
    (void)model_.delete_selection();
    tell_remark();
    edited();
}

void GridView::pasted(const std::string& message)
{
    finish_rename(false);
    end_drag();
    show_message(message);
    const auto now = model_.selection();
    edited();
    if (now.kind == GridModel::Selection::Kind::track) {
        reveal_track(now.track);
    }
}

void GridView::duplicate_selected()
{
    const auto before = model_.selection();
    if (model_.duplicate_selection()) {
        show_message({});
        const auto after = model_.selection();
        if (after.kind == GridModel::Selection::Kind::track) {
            reveal_track(after.track);
        } else if (after.kind == GridModel::Selection::Kind::scene
                   || after.kind == GridModel::Selection::Kind::clip) {
            reveal_scene(after.scene);
        }
    } else if (before.kind == GridModel::Selection::Kind::clip) {
        show_message(model_.selected_slots().size() > 1
                         ? "There is not an empty Slot below each of these clips to copy it into."
                         : "There is no empty Slot below this clip to copy it into.");
    }
    edited();
}

void GridView::clear_sound_of_selected()
{
    model_.clear_sound_of_selection();
}

void GridView::group_selected()
{
    finish_rename(false);
    end_drag();
    const bool grouped = model_.group_selection();
    edited();
    if (grouped) {
        reveal_track(model_.selection().track);
    }
}

void GridView::ungroup_selected()
{
    finish_rename(false);
    end_drag();
    (void)model_.ungroup_selection();
    edited();
}

// While controllers are mapped, what is selected is what the next pad is for.
bool GridView::pick_selected()
{
    using Kind = GridModel::Selection::Kind;
    if (!maps()) {
        return false;
    }
    const GridModel::Selection now = model_.selection();
    if (now.kind == Kind::scene) {
        show_message(controllers_->pick(model_.scene_id(now.scene)));
    } else if (now.kind == Kind::clip || now.kind == Kind::empty_slot) {
        show_message(controllers_->pick(ControllerMapModel::Slot{model_.track_id(now.track),
                                                                 model_.scene_id(now.scene)}));
    }
    return true;
}

void GridView::launch_selected()
{
    if (pick_selected()) {
        return;
    }
    (void)model_.launch_selection();
    tell_remark();
    reveal_selected_scene();
}

void GridView::tell_remark()
{
    if (const std::string remark = model_.take_remark(); !remark.empty()) {
        show_message(remark);
    }
}

void GridView::record_selected_scene()
{
    model_.record_selected_scene();
    tell_remark();
}

void GridView::record_below()
{
    model_.record_below();
    tell_remark();
    edited();
}

void GridView::press_launch_selected()
{
    if (pick_selected()) {
        return;
    }
    (void)model_.press_launch_selection();
    tell_remark();
    reveal_selected_scene();
}

void GridView::reveal_selected_scene()
{
    if (const auto now = model_.selection(); now.kind == GridModel::Selection::Kind::scene) {
        reveal_scene(now.scene);
    }
    repaint();
}

void GridView::release_launch()
{
    model_.release_launch();
}

void GridView::focusLost(FocusChangeType)
{
    // A key that goes up elsewhere is not heard here.
    if (!isMouseButtonDown(true)) {
        model_.release_launch();
    }
}

// ---- The keys ------------------------------------------------------------------

std::optional<PaintedPart> GridView::selected_part() const
{
    const auto selection = model_.selection();
    // Of several tracks it is the one whose chain is shown, and of several clips the one shown.
    using Kind = GridModel::Selection::Kind;
    const juce::String name =
        selection.kind == Kind::track ? utf8(model_.track_name(selection.track))
        : selection.kind == Kind::clip || selection.kind == Kind::empty_slot
            ? utf8(model_.track_name(selection.track)) + ", "
                  + utf8(model_.scene_label(selection.scene))
            : juce::String();
    std::optional<PaintedPart> found;
    const auto look_in = [&](const juce::Component& in, const PaintsParts& painter) {
        for (PaintedPart part : painter.painted_parts()) {
            if (!part.selected || (found && (name.isEmpty() || part.name != name))) {
                continue;
            }
            part.bounds = getLocalArea(&in, part.bounds)
                              .getIntersection(getLocalArea(in.getParentComponent(),
                                                            in.getParentComponent()->getLocalBounds()));
            found = std::move(part);
        }
    };
    look_in(*header_, *header_);
    look_in(*pinned_, *pinned_);
    look_in(*scenes_view_, *scenes_view_);
    look_in(*body_, *body_);
    return found;
}

std::optional<juce::Rectangle<int>> GridView::focus_within() const
{
    const auto part = selected_part();
    return part && !part->bounds.isEmpty() ? std::optional(part->bounds) : std::nullopt;
}

juce::String GridView::told() const
{
    const auto part = selected_part();
    if (!part) {
        return {};
    }
    return part->role + " " + part->name + (part->value.isEmpty() ? juce::String() : ": " + part->value)
           + (part->on ? ", plays" : "") + (part->pending ? ", waits" : "");
}

std::unique_ptr<juce::AccessibilityHandler> GridView::createAccessibilityHandler()
{
    return handler_for_parts(*this, [this] { return told(); });
}

void GridView::go_by(juce::Point<int> way, bool extend)
{
    using Kind = GridModel::Selection::Kind;
    const auto now = model_.selection();
    // Where a track stands: those with Slots, the Returns, and Main.
    const auto slots = columns();
    auto heads = slots;
    std::ranges::copy(returns(), std::back_inserter(heads));
    const std::size_t scenes = scenes_shown();
    const auto place_of = [](const std::vector<std::size_t>& all, std::size_t track) {
        return static_cast<int>(std::ranges::find(all, track) - all.begin());
    };
    const auto to_head = [&](int column) {
        if (column >= static_cast<int>(heads.size())) {
            model_.select_main();
        } else if (column >= 0) {
            const std::size_t track = heads[static_cast<std::size_t>(column)];
            extend ? model_.select_tracks_to(track) : model_.select_track(track);
            reveal_track(track);
        }
    };
    const auto to_slot = [&](int column, int scene) {
        if (scene < 0) {
            to_head(column);
            return;
        }
        const auto row = std::min(static_cast<std::size_t>(scene), scenes - 1);
        if (column < 0) {
            model_.select_scene(row);
        } else {
            const auto at = std::min(static_cast<std::size_t>(column), slots.size() - 1);
            model_.select_slot(slots[at], row);
            reveal_track(slots[at]);
        }
        reveal_scene(row);
    };
    switch (now.kind) {
    case Kind::none:
        if (slots.empty()) {
            model_.select_main();
        } else {
            to_slot(0, scenes > 0 ? 0 : -1);
        }
        break;
    case Kind::main:
        if (way.x < 0) {
            to_head(static_cast<int>(heads.size()) - 1);
        }
        break;
    case Kind::track: {
        // Of several it goes on from the end that Shift moves.
        const auto several = model_.selected_tracks();
        const std::size_t end = several.size() < 2              ? now.track
                                : several.front() == now.track ? several.back()
                                                               : several.front();
        const int column = place_of(heads, end);
        if (way.x != 0) {
            to_head(column + way.x);
        } else if (way.y > 0 && scenes > 0 && column < static_cast<int>(slots.size())) {
            to_slot(column, 0);
        }
        break;
    }
    case Kind::scene:
        if (way.y != 0) {
            to_slot(-1, std::max(0, static_cast<int>(now.scene) + way.y));
        } else if (way.x > 0 && !slots.empty()) {
            to_slot(0, static_cast<int>(now.scene));
        }
        break;
    case Kind::clip:
    case Kind::empty_slot: {
        if (!extend) {
            to_slot(place_of(slots, now.track) + way.x, static_cast<int>(now.scene) + way.y);
            break;
        }
        const auto end = model_.slots_end();
        const int column = place_of(slots, end.track) + way.x;
        const int scene = static_cast<int>(end.scene) + way.y;
        if (column >= 0 && column < static_cast<int>(slots.size()) && scene >= 0
            && scene < static_cast<int>(scenes)) {
            const std::size_t track = slots[static_cast<std::size_t>(column)];
            model_.select_slots_to(track, static_cast<std::size_t>(scene));
            reveal_track(track);
            reveal_scene(static_cast<std::size_t>(scene));
        }
        break;
    }
    }
}

void GridView::move_by(juce::Point<int> way)
{
    using Kind = GridModel::Selection::Kind;
    const auto now = model_.selection();
    if (now.kind == Kind::track && way.x != 0) {
        reveal_track(way.x < 0 ? model_.move_track_left(now.track)
                               : model_.move_track_right(now.track));
    } else if (now.kind == Kind::scene && way.y != 0) {
        const int to = static_cast<int>(now.scene) + way.y;
        if (to >= 0 && to < static_cast<int>(scenes_shown())) {
            model_.move_scene(now.scene, static_cast<std::size_t>(to));
            tell_remark();
            reveal_scene(static_cast<std::size_t>(to));
        }
    } else if (now.kind == Kind::clip) {
        const auto all = columns();
        const int column =
            static_cast<int>(std::ranges::find(all, now.track) - all.begin()) + way.x;
        const int scene = static_cast<int>(now.scene) + way.y;
        if (column < 0 || column >= static_cast<int>(all.size()) || scene < 0
            || scene >= static_cast<int>(scenes_shown())) {
            return;
        }
        const std::size_t track = all[static_cast<std::size_t>(column)];
        const std::string problem = model_.carry_slots(
            {now.track, now.scene}, {track, static_cast<std::size_t>(scene)}, false);
        show_message(problem.empty() ? model_.take_remark() : problem);
        if (problem.empty()) {
            reveal_track(track);
            reveal_scene(static_cast<std::size_t>(scene));
        }
    }
    edited();
}

bool GridView::keyPressed(const juce::KeyPress& key)
{
    if (is_menu_key(key)) {
        if (model_.selection().kind != GridModel::Selection::Kind::none) {
            show_selection_menu();
        }
        return true;
    }
    const auto way = arrow_of(key);
    if (!way || key.getModifiers().isCommandDown()) {
        return false;
    }
    end_drag();
    show_message({}); // what the last action said is old now
    if (key.getModifiers().isAltDown()) {
        move_by(*way);
    } else {
        go_by(*way, key.getModifiers().isShiftDown());
    }
    key_mouse::keys_went();
    repaint();
    if (auto* const handler = getAccessibilityHandler()) {
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
    }
    return true;
}

void GridView::show_message(const std::string& message)
{
    if (on_message) {
        on_message(message);
    }
}

// ---- Renaming ---------------------------------------------------------------------

std::optional<juce::Rectangle<int>> GridView::rename_bounds() const
{
    switch (rename_.kind) {
    case RenameTarget::Kind::none:
        return std::nullopt;
    case RenameTarget::Kind::track: {
        const auto track = model_.track_position(rename_.track);
        for (const Header* const header : {header_.get(), pinned_.get()}) {
            for (const auto& place : header->places()) {
                if (track && place.track == track) {
                    return getLocalArea(header, place.bounds);
                }
            }
        }
        return std::nullopt;
    }
    case RenameTarget::Kind::scene: {
        const auto scene = model_.scene_position(rename_.scene);
        if (!scene) {
            return std::nullopt;
        }
        return getLocalArea(scenes_view_.get(), scenes_view_->bounds_of(*scene));
    }
    case RenameTarget::Kind::clip: {
        const auto track = model_.track_position(rename_.track);
        const auto scene = model_.scene_position(rename_.scene);
        const auto bounds = track && scene ? bounds_of({*track, *scene}) : std::nullopt;
        if (!bounds) {
            return std::nullopt;
        }
        return bounds->translated(body_clip_.getX() - scroll_x(), body_clip_.getY() - scroll_y_);
    }
    }
    return std::nullopt;
}

void GridView::begin_rename(RenameTarget target)
{
    finish_rename(false);
    if (timeline_) {
        const auto track = model_.track_position(target.track);
        if (target.kind == RenameTarget::Kind::track && track && !model_.is_return(*track)) {
            if (rename_row) {
                rename_row(target.track);
            }
            return;
        }
        if (target.kind != RenameTarget::Kind::track) {
            leave_timeline();
        }
    }
    if (target.kind != RenameTarget::Kind::none && model_.held_back()) {
        return;
    }
    rename_ = target;
    std::string current;
    switch (target.kind) {
    case RenameTarget::Kind::none:
        return;
    case RenameTarget::Kind::track: {
        const auto track = model_.track_position(target.track);
        if (!track) {
            rename_ = {};
            return;
        }
        reveal_track(*track);
        current = model_.track_name(*track);
        break;
    }
    case RenameTarget::Kind::scene: {
        const auto scene = model_.scene_position(target.scene);
        if (!scene) {
            rename_ = {};
            return;
        }
        reveal_scene(*scene);
        current = model_.scene_name(*scene);
        break;
    }
    case RenameTarget::Kind::clip: {
        const auto track = model_.track_position(target.track);
        const auto scene = model_.scene_position(target.scene);
        if (!track || !scene) {
            rename_ = {};
            return;
        }
        reveal_track(*track);
        reveal_scene(*scene);
        current = model_.slot(*track, *scene).name;
        break;
    }
    }
    editor_ = std::make_unique<juce::TextEditor>();
    editor_->setTitle("Name");
    editor_->setMultiLine(false);
    editor_->setText(juce::String(current), false);
    editor_->selectAll();
    // The editor owns its keys, so Delete and the letters edit the name and
    // never reach the Grid's shortcuts.
    editor_->onReturnKey = [this] { finish_rename(true); };
    editor_->onEscapeKey = [this] { finish_rename(false); };
    editor_->onFocusLost = [this] { finish_rename(true); };
    addAndMakeVisible(*editor_);
    if (const auto bounds = rename_bounds()) {
        editor_->setBounds(*bounds);
    }
    editor_->grabKeyboardFocus();
}

void GridView::finish_rename(bool apply)
{
    if (!editor_) {
        return;
    }
    // Taken out first: this is called from the editor's own callbacks.
    const auto target = rename_;
    auto editor = std::shared_ptr<juce::TextEditor>(std::move(editor_));
    rename_ = {};
    const std::string name = editor->getText().toStdString();
    removeChildComponent(editor.get());
    juce::MessageManager::callAsync([editor] {}); // destroyed after the callback returns
    if (apply) {
        switch (target.kind) {
        case RenameTarget::Kind::track:
            if (const auto track = model_.track_position(target.track); track && !name.empty()) {
                model_.rename_track(*track, name);
            }
            break;
        case RenameTarget::Kind::scene:
            if (const auto scene = model_.scene_position(target.scene)) {
                model_.rename_scene(*scene, name);
            }
            break;
        case RenameTarget::Kind::clip:
            if (const auto track = model_.track_position(target.track),
                scene = model_.scene_position(target.scene);
                track && scene && !name.empty() && model_.holds_clip(*track, *scene)) {
                model_.rename_clip(*track, *scene, name);
            }
            break;
        case RenameTarget::Kind::none:
            break;
        }
    }
    edited();
}

// ---- Importing -----------------------------------------------------------------------

void GridView::make_midi_clip(Cell cell)
{
    show_message(model_.create_midi_clip(cell.track, cell.scene));
    model_.select_slot(cell.track, cell.scene);
    repaint();
}

void GridView::choose_file(Cell cell)
{
    const bool midi = model_.is_midi_track(cell.track);
    const engine::TrackId track = model_.track_id(cell.track);
    const engine::SceneId scene = model_.scene_id(cell.scene);
    chooser_ = std::make_unique<juce::FileChooser>(
        midi ? "Import a MIDI file into the Slot" : "Import an audio file into the Slot",
        juce::File(), midi ? midi_files : juce::String(audio_file_patterns()));
    juce::Component::SafePointer<GridView> self(this);
    chooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [self, track, scene](const juce::FileChooser& chooser) {
            const juce::File file = chooser.getResult();
            if (self == nullptr || file == juce::File()) {
                return;
            }
            // The Slot may have moved while the chooser was open.
            const auto t = self->model_.track_position(track);
            const auto s = self->model_.scene_position(scene);
            if (t && s) {
                self->import({*t, *s}, file);
            }
        });
}

void GridView::import(Cell cell, const juce::File& file)
{
    const std::string problem = model_.import_file(cell.track, cell.scene, path_of(file));
    show_message(problem);
    if (problem.empty()) {
        model_.select_slot(cell.track, cell.scene);
    }
    edited();
}

bool GridView::isInterestedInFileDrag(const juce::StringArray&)
{
    return true; // several can go on to the Timeline
}

void GridView::fileDragMove(const juce::StringArray&, int x, int y)
{
    if (const auto shown = switch_at(localPointToGlobal(juce::Point<int>(x, y)));
        shown && *shown != timeline_ && on_timeline) {
        on_timeline(*shown);
    }
}

void GridView::filesDropped(const juce::StringArray& files, int x, int y)
{
    if (timeline_ || !body_clip_.getBounds().contains(x, y)) {
        return;
    }
    if (files.size() != 1) {
        show_message("One file at a time goes into a Slot.");
        return;
    }
    if (const auto cell = cell_at(body_point({x, y}))) {
        import(*cell, juce::File(files[0]));
    }
}

std::optional<BrowserModel::Place> GridView::place_at(juce::Point<int> screen) const
{
    using At = BrowserModel::Place::Kind;
    const auto at = getLocalPoint(nullptr, screen);
    if (timeline_ || !getLocalBounds().contains(at)) {
        return std::nullopt;
    }
    const bool in_body = body_clip_.getBounds().contains(at);
    if (in_body) {
        if (const auto cell = cell_at(body_point(at))) {
            return BrowserModel::Place{.kind = At::slot, .track = cell->track, .scene = cell->scene};
        }
        return BrowserModel::Place{.kind = At::free, .scene = scene_at(body_point(at).y).value_or(0)};
    }
    if (const auto track = track_point(at); track && at.y < body_clip_.getY()) {
        return BrowserModel::Place{.kind = At::track, .track = track->column};
    }
    return std::nullopt;
}

} // namespace evenflow::app
