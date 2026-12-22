// SPDX-License-Identifier: AGPL-3.0-or-later

#include "grid_view.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>
#include "juce_text.hpp"
#include "keyboard_focus.hpp"
#include "painted_parts.hpp"

#include <evenflow/app/clip_model.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace evenflow::app {

namespace {

namespace layout = grid_layout;

constexpr int refreshes_per_second = 30;
// The bars of the Groups that a column is in come above its name: the outermost
// at the top, and as many as there is room for.
constexpr int header_top = 12;
constexpr int bar_top = 2;
constexpr int bar_step = 3;
constexpr std::size_t bars_shown = 3;
constexpr int fold_width = 20;
constexpr int name_height = 24;
constexpr int stop_height = 26;
constexpr int header_height = header_top + name_height + layout::gap + stop_height + layout::gap;
constexpr int message_height = 24;
// A Slot's or Scene's left edge launches it when pressed (GRID-4); the rest of
// it selects and starts a drag.
constexpr int launch_zone = 28;
// A drag starts after the mouse has moved this far.
constexpr int drag_threshold = 6;
// A pending Slot blinks, on and off this many times a second.
constexpr juce::uint32 pending_blink_ms = 250;

std::optional<juce::Colour> colour_of_part(const std::optional<engine::Colour>& colour)
{
    return colour ? std::optional(juce::Colour(colour->red, colour->green, colour->blue))
                  : std::nullopt;
}

juce::String text_of(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str());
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

    void show(const juce::String& group, bool folded)
    {
        const juce::String title = (folded ? "Unfold " : "Fold ") + group;
        if (title != getTitle()) {
            setTitle(title);
            setTooltip(folded ? "Shows the tracks in this Group" : "Hides the tracks in this Group");
        }
        if (std::exchange(folded_, folded) != folded) {
            repaint();
        }
    }

private:
    void paintButton(juce::Graphics& g, bool, bool) override
    {
        const auto box = getLocalBounds().toFloat().withSizeKeepingCentre(10.0f, 10.0f);
        juce::Path triangle;
        if (folded_) {
            triangle.addTriangle(box.getTopLeft(), box.getBottomLeft(),
                                 {box.getRight(), box.getCentreY()});
        } else {
            triangle.addTriangle(box.getTopLeft(), box.getTopRight(),
                                 {box.getCentreX(), box.getBottom()});
        }
        g.setColour(parts::to_juce(look::ink));
        g.fillPath(triangle);
    }

    bool folded_ = false;
};

// ---- The three scrolled parts ----------------------------------------------

// The track names and Stop controls.
class GridView::Header final : public juce::Component, public PaintsParts {
public:
    explicit Header(GridView& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override
    {
        const auto clip = g.getClipBounds();
        g.setFont(parts::font(look::usual_text));
        const auto columns = owner_.columns();
        for (std::size_t column = 0; column < columns.size(); ++column) {
            const std::size_t track = columns[column];
            const auto cell = juce::Rectangle<int>(layout::column_x(column), header_top,
                                                   layout::column_width, name_height);
            if (!cell.withTop(0).withWidth(cell.getWidth() + layout::gap).intersects(clip)) {
                continue;
            }
            const auto next = column + 1 < columns.size()
                                  ? owner_.model_.groups_over(columns[column + 1])
                                  : std::vector<std::size_t>{};
            paint_groups(g, column, owner_.model_.groups_over(track), next);
            const auto back = colour_or(owner_.model_.track_colour(track), parts::to_juce(look::field));
            g.setColour(back);
            g.fillRoundedRectangle(cell.toFloat(), 3.0f);
            if (owner_.model_.is_track_selected(track)) {
                g.setColour(parts::to_juce(look::ink));
                g.drawRoundedRectangle(cell.toFloat().reduced(1.0f), 3.0f, 2.0f);
            }
            auto text = cell.reduced(6, 0);
            if (owner_.model_.is_group(track)) {
                text.setLeft(cell.getX() + fold_width); // its fold button is there
            }
            g.setColour(text_on(back));
            g.setFont(parts::font(look::smallest_text));
            g.drawText(kind_of(owner_.model_, track), text.removeFromRight(36),
                       juce::Justification::centredRight);
            g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
            g.drawText(juce::String(owner_.model_.track_name(track)), text,
                       juce::Justification::centredLeft, true);
        }
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        const Drag& drag = owner_.drag_;
        if (drag.kind != Drag::Kind::track || !drag.active) {
            return;
        }
        const auto from = owner_.model_.track_position(drag.track);
        if (!from) {
            return;
        }
        const auto drop =
            owner_.model_.track_drop(*from, owner_.track_point(owner_.body_point(drag.pointer).x));
        if (!drop) {
            return;
        }
        // The line where it goes, and the Group that it goes into.
        g.setColour(parts::to_juce(look::live));
        const auto before = static_cast<std::size_t>(std::ranges::count_if(
            owner_.columns(), [&](std::size_t track) { return track < drop->position; }));
        g.fillRect(layout::column_x(before) - layout::gap, header_top, layout::gap,
                   header_height - header_top);
        if (drop->group) {
            const auto group = owner_.model_.track_position(*drop->group);
            if (const auto column = group ? owner_.column_of(*group) : std::nullopt) {
                g.drawRoundedRectangle(juce::Rectangle<int>(layout::column_x(*column), header_top,
                                                            layout::column_width, name_height)
                                           .toFloat()
                                           .reduced(1.0f),
                                       3.0f, 2.0f);
            }
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        const GridModel& model = owner_.model_;
        std::vector<PaintedPart> parts;
        const auto columns = owner_.columns();
        for (std::size_t column = 0; column < columns.size(); ++column) {
            const std::size_t track = columns[column];
            PaintedPart part;
            part.role = "track";
            part.name = text_of(model.track_name(track));
            part.value = kind_of(model, track);
            part.bounds = {layout::column_x(column), header_top, layout::column_width,
                           name_height};
            part.colour = colour_of_part(model.track_colour(track));
            part.selected = model.is_track_selected(track);
            parts.push_back(part);
        }
        return parts;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        owner_.grabKeyboardFocus();
        owner_.end_drag();
        owner_.show_message({}); // what the last action said is old now
        const auto track = owner_.track_at(event.x);
        if (!track) {
            owner_.model_.clear_selection();
            owner_.repaint();
            return;
        }
        pressed_among_several_ = false;
        if (event.mods.isPopupMenu()) {
            owner_.model_.pick_track(*track);
            owner_.show_selection_menu();
        } else if (event.mods.isCommandDown()) {
            owner_.model_.toggle_track(*track);
        } else if (event.mods.isShiftDown()) {
            owner_.model_.select_tracks_to(*track);
        } else {
            // All that are selected may be dragged: one is selected alone when
            // the button comes up.
            pressed_among_several_ = owner_.model_.is_track_selected(*track)
                                     && owner_.model_.selected_tracks().size() > 1;
            owner_.model_.pick_track(*track);
            owner_.drag_ = Drag::started(Drag::Kind::track, owner_.model_.track_id(*track), {});
        }
        owner_.repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        if (const auto track = owner_.track_at(event.x); track && !event.mods.isPopupMenu()) {
            owner_.begin_rename({RenameTarget::Kind::track, owner_.model_.track_id(*track), {}});
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (owner_.drag_.kind != Drag::Kind::track) {
            return;
        }
        if (!owner_.drag_.active && event.getDistanceFromDragStart() < drag_threshold) {
            return;
        }
        owner_.drag_.active = true;
        owner_.drag_.pointer = event.getEventRelativeTo(&owner_).getPosition();
        repaint();
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (owner_.drag_.kind == Drag::Kind::track && owner_.drag_.active) {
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
    // A bar for each Group that the column is in, on to the next column if that
    // is in it too: what belongs together is under one bar (GRP-5).
    void paint_groups(juce::Graphics& g, std::size_t column, const std::vector<std::size_t>& groups,
                      const std::vector<std::size_t>& next) const
    {
        for (std::size_t n = 0; n < std::min(groups.size(), bars_shown); ++n) {
            const bool goes_on = n < next.size() && next[n] == groups[n];
            g.setColour(colour_or(owner_.model_.track_colour(groups[n]), parts::to_juce(look::muted)));
            g.fillRect(layout::column_x(column), bar_top + static_cast<int>(n) * bar_step,
                       layout::column_width + (goes_on ? layout::gap : 0), bar_step - 1);
        }
    }

    GridView& owner_;
    bool pressed_among_several_ = false;
};

// The Slots.
class GridView::Body final : public juce::Component, public PaintsParts {
public:
    explicit Body(GridView& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override
    {
        const auto clip = g.getClipBounds();
        g.setFont(parts::font(look::usual_text));
        const auto selection = owner_.model_.selection();
        // A launched clip blinks until its boundary (GRID-5, UI-3).
        const bool blink_on = juce::Time::getMillisecondCounter() / pending_blink_ms % 2 == 0;
        const auto columns = owner_.columns();
        for (std::size_t column = 0; column < columns.size(); ++column) {
            if (layout::column_x(column) + layout::column_width < clip.getX()
                || layout::column_x(column) > clip.getRight()) {
                continue;
            }
            const std::size_t track = columns[column];
            if (owner_.model_.is_return(track)) {
                continue; // it has no Slots (SEND-1)
            }
            const bool group = owner_.model_.is_group(track);
            for (std::size_t scene = 0; scene < owner_.scenes_shown(); ++scene) {
                const auto cell = slot_bounds(column, scene);
                if (!cell.intersects(clip)) {
                    continue;
                }
                const auto bounds = cell.toFloat();
                const auto slot = owner_.model_.slot(track, scene);
                const bool selected = selection.track == track && selection.scene == scene
                                      && (selection.kind == GridModel::Selection::Kind::clip
                                          || selection.kind
                                                 == GridModel::Selection::Kind::empty_slot);
                if (!slot.filled) {
                    g.setColour(parts::to_juce(look::line));
                    g.drawRoundedRectangle(bounds.reduced(0.5f), 3.0f, 1.0f);
                    if (group || slot.stop_mark) {
                        // Its left edge stops the track (GRID-40), or the tracks (GRP-6).
                        g.drawRect(bounds.withWidth(static_cast<float>(launch_zone))
                                       .withSizeKeepingCentre(9.0f, 9.0f),
                                   1.0f);
                    }
                } else {
                    // A clip whose file is missing is drained of colour and
                    // outlined in red, so it is not taken for one that plays
                    // (AUD-50, UI-22).
                    // A Group's, which holds no clip itself, is fainter than one.
                    const auto base = colour_or(slot.colour, parts::to_juce(look::muted))
                                          .withMultipliedAlpha(group ? 0.6f : 1.0f);
                    const auto back = parts::to_juce(look::ground)
                                          .overlaidWith(slot.offline ? base.withMultipliedAlpha(0.25f)
                                                                     : base);
                    g.setColour(back);
                    g.fillRoundedRectangle(bounds, 3.0f);
                    if (slot.offline) {
                        g.setColour(parts::to_juce(look::warning));
                        const juce::Path outline = [&bounds] {
                            juce::Path path;
                            path.addRoundedRectangle(bounds.reduced(1.0f), 3.0f);
                            return path;
                        }();
                        const float dashes[] = {4.0f, 3.0f};
                        juce::Path dashed;
                        juce::PathStrokeType(1.5f).createDashedStroke(dashed, outline, dashes, 2);
                        g.fillPath(dashed);
                    }
                    if (slot.pending) {
                        g.setColour(blink_on ? parts::to_juce(look::live) : juce::Colours::transparentBlack);
                        g.drawRoundedRectangle(bounds.reduced(1.0f), 3.0f, 2.0f);
                    } else if (slot.playing) {
                        g.setColour(parts::to_juce(look::live));
                        g.drawRoundedRectangle(bounds.reduced(1.0f), 3.0f, 2.0f);
                    }
                    if (slot.playing && !group) {
                        // How far through the clip (UI-3).
                        const auto bar = bounds.reduced(3.0f).removeFromBottom(3.0f);
                        g.setColour(text_on(back));
                        g.fillRect(bar.withWidth(bar.getWidth() * static_cast<float>(slot.progress)));
                    }
                    g.setColour(text_on(back));
                    auto text = bounds.reduced(8.0f, 0.0f);
                    if (slot.launch_mode != engine::LaunchMode::trigger) {
                        // What its left edge does, if not only launch (UI-35).
                        g.setFont(parts::font(look::smallest_text));
                        g.drawText(juce::String(launch_mode_name(slot.launch_mode)),
                                   text.removeFromRight(40.0f), juce::Justification::centredRight,
                                   false);
                        g.setFont(parts::font(look::usual_text));
                    }
                    if (slot.next_action) {
                        // That another follows by itself, and how soon (UI-35).
                        g.setFont(parts::font(look::smallest_text));
                        g.drawText(juce::String::fromUTF8("\xe2\x86\x93")
                                       + juce::String(slot.next_left),
                                   text.removeFromRight(slot.playing ? 34.0f : 12.0f),
                                   juce::Justification::centredRight, false);
                        g.setFont(parts::font(look::usual_text));
                    }
                    const juce::String marker = slot.playing
                                                    ? juce::String::fromUTF8("\xe2\x96\xb6 ")
                                                    : juce::String::fromUTF8("\xe2\x96\xb7 ");
                    g.drawText(marker + juce::String(slot.name)
                                   + (slot.offline ? juce::String(" (offline)") : juce::String()),
                               text, juce::Justification::centredLeft, true);
                }
                if (selected) {
                    g.setColour(parts::to_juce(look::ink));
                    g.drawRoundedRectangle(bounds.reduced(0.5f), 3.0f, 2.0f);
                }
            }
        }
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        const Drag& drag = owner_.drag_;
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
        const auto ghost = juce::Rectangle<int>(layout::column_width, layout::slot_height)
                               .withCentre(point);
        g.setColour(colour_or(slot.colour, parts::to_juce(look::muted)).withAlpha(0.7f));
        g.fillRoundedRectangle(ghost.toFloat(), 3.0f);
        g.setColour(text_on(colour_or(slot.colour, parts::to_juce(look::muted))));
        g.drawText((drag.copy ? "+ " : "") + juce::String(slot.name), ghost.reduced(8, 0).toFloat(),
                   juce::Justification::centredLeft, true);
    }

    // Each is named by its track and Scene, and shows its clip.
    std::vector<PaintedPart> painted_parts() const override
    {
        using Kind = GridModel::Selection::Kind;
        const GridModel& model = owner_.model_;
        const auto selection = model.selection();
        const bool slot_selected =
            selection.kind == Kind::clip || selection.kind == Kind::empty_slot;
        std::vector<PaintedPart> parts;
        const auto columns = owner_.columns();
        for (std::size_t column = 0; column < columns.size(); ++column) {
            const std::size_t track = columns[column];
            if (model.is_return(track)) {
                continue;
            }
            for (std::size_t scene = 0; scene < owner_.scenes_shown(); ++scene) {
                const auto slot = model.slot(track, scene);
                PaintedPart part;
                part.role = "slot";
                part.name = text_of(model.track_name(track)) + ", "
                            + text_of(model.scene_label(scene));
                if (slot.filled) {
                    part.value = text_of(slot.name) + (slot.offline ? " (offline)" : "");
                    if (slot.launch_mode != engine::LaunchMode::trigger) {
                        part.value << ", " << juce::String(launch_mode_name(slot.launch_mode));
                    }
                    if (slot.next_action) {
                        part.value << ", Next Action";
                    }
                    if (!slot.next_left.empty()) {
                        part.value << " in " << juce::String(slot.next_left);
                    }
                    part.colour = colour_of_part(slot.colour);
                }
                part.bounds = slot_bounds(column, scene);
                part.on = slot.playing;
                part.pending = slot.pending;
                part.selected =
                    slot_selected && selection.track == track && selection.scene == scene;
                parts.push_back(part);
                if (slot.playing) {
                    parts.push_back({.role = "progress",
                                     .name = part.name,
                                     .value = juce::String(100.0 * slot.progress, 1) + " %",
                                     .bounds = part.bounds});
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
        model.select_slot(cell->track, cell->scene);
        owner_.repaint();
        if (event.mods.isPopupMenu()) {
            owner_.show_selection_menu();
            return;
        }
        if (model.is_group(cell->track)) {
            // Nothing goes in a Group's Slot (GRP-3), but its tracks' clips are
            // launched from there (GRP-6).
            if (on_launch_zone(*cell, event.x)) {
                model.press_launch(cell->track, cell->scene);
            }
        } else if (model.slot(cell->track, cell->scene).filled) {
            if (on_launch_zone(*cell, event.x)) {
                model.press_launch(cell->track, cell->scene);
            } else {
                owner_.drag_ = Drag::started(Drag::Kind::clip, model.track_id(cell->track),
                                             model.scene_id(cell->scene));
            }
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
        if (owner_.drag_.kind != Drag::Kind::clip) {
            return;
        }
        if (!owner_.drag_.active && event.getDistanceFromDragStart() < drag_threshold) {
            return;
        }
        owner_.drag_.active = true;
        owner_.drag_.copy = event.mods.isAltDown() || event.mods.isCtrlDown();
        owner_.drag_.pointer = event.getEventRelativeTo(&owner_).getPosition();
        repaint();
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        owner_.model_.release_launch();
        if (owner_.drag_.kind == Drag::Kind::clip && owner_.drag_.active) {
            owner_.drag_.copy = event.mods.isAltDown() || event.mods.isCtrlDown();
            owner_.finish_drag(event.getPosition());
        }
        owner_.end_drag();
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        const auto cell = owner_.cell_at(event.getPosition());
        if (cell && !event.mods.isPopupMenu() && !owner_.model_.is_group(cell->track)
            && owner_.model_.slot(cell->track, cell->scene).filled
            && !on_launch_zone(*cell, event.x)) {
            owner_.begin_rename({RenameTarget::Kind::clip, owner_.model_.track_id(cell->track),
                                 owner_.model_.scene_id(cell->scene)});
        }
    }

private:
    [[nodiscard]] bool on_launch_zone(Cell cell, int x) const
    {
        const auto bounds = owner_.bounds_of(cell);
        return bounds && x - bounds->getX() < launch_zone;
    }

    GridView& owner_;
};

// The Scene launch controls.
class GridView::Scenes final : public juce::Component, public PaintsParts {
public:
    explicit Scenes(GridView& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override
    {
        const auto clip = g.getClipBounds();
        g.setFont(parts::font(look::usual_text));
        const auto selection = owner_.model_.selection();
        for (std::size_t scene = 0; scene < owner_.scenes_shown(); ++scene) {
            const auto bounds = juce::Rectangle<int>(0, layout::row_y(scene), layout::column_width,
                                                      layout::slot_height);
            if (!bounds.intersects(clip)) {
                continue;
            }
            const auto back = colour_or(owner_.model_.scene_colour(scene), parts::to_juce(look::field));
            g.setColour(back);
            g.fillRoundedRectangle(bounds.toFloat(), 3.0f);
            if (selection.kind == GridModel::Selection::Kind::scene && selection.scene == scene) {
                g.setColour(parts::to_juce(look::ink));
                g.drawRoundedRectangle(bounds.toFloat().reduced(1.0f), 3.0f, 2.0f);
            }
            if (owner_.model_.scene_pending(scene)
                && juce::Time::getMillisecondCounter() / pending_blink_ms % 2 == 0) {
                g.setColour(parts::to_juce(look::live));
                g.drawRoundedRectangle(bounds.toFloat().reduced(1.0f), 3.0f, 2.0f);
            }
            g.setColour(text_on(back));
            auto text = bounds.toFloat().reduced(8.0f, 0.0f);
            // What it sets as it starts (GRID-45), at the right.
            if (const auto time = text_of(owner_.model_.scene_time_label(scene));
                time.isNotEmpty()) {
                const auto font = g.getCurrentFont();
                g.setFont(parts::font(look::smallest_text));
                g.drawText(time, text.removeFromRight(text.getWidth() * 0.55f),
                           juce::Justification::centredRight, true);
                g.setFont(font);
            }
            g.drawText(juce::String::fromUTF8("\xe2\x96\xb6 ")
                           + juce::String(owner_.model_.scene_label(scene)),
                       text, juce::Justification::centredLeft, true);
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
            layout::row_drop_index(owner_.body_point(drag.pointer).y, owner_.scenes_.size());
        const int y = to < *from ? layout::row_y(to) : layout::row_y(to) + layout::slot_height;
        g.setColour(parts::to_juce(look::live));
        g.fillRect(0, y - 1, layout::column_width, 3);
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        const GridModel& model = owner_.model_;
        const auto selection = model.selection();
        std::vector<PaintedPart> parts;
        for (std::size_t scene = 0; scene < owner_.scenes_shown(); ++scene) {
            PaintedPart part;
            part.role = "scene";
            part.name = text_of(model.scene_label(scene));
            part.value = text_of(model.scene_name(scene));
            if (const auto time = text_of(model.scene_time_label(scene)); time.isNotEmpty()) {
                part.value << (part.value.isEmpty() ? "" : ", ") << time;
            }
            part.bounds = {0, layout::row_y(scene), layout::column_width, layout::slot_height};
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
        if (!scene || event.x >= layout::column_width) {
            owner_.model_.clear_selection();
            owner_.repaint();
            return;
        }
        owner_.model_.select_scene(*scene);
        owner_.repaint();
        if (event.mods.isPopupMenu()) {
            owner_.show_selection_menu();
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
            scene && event.x >= launch_zone && event.x < layout::column_width
            && !event.mods.isPopupMenu()) {
            owner_.begin_rename({RenameTarget::Kind::scene, {}, owner_.model_.scene_id(*scene)});
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (owner_.drag_.kind != Drag::Kind::scene) {
            return;
        }
        if (!owner_.drag_.active && event.getDistanceFromDragStart() < drag_threshold) {
            return;
        }
        owner_.drag_.active = true;
        owner_.drag_.pointer = event.getEventRelativeTo(&owner_).getPosition();
        repaint();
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
};

// ---- The view ---------------------------------------------------------------

GridView::GridView(GridModel& model, SharedScroll& scroll) : model_(model), shared_(scroll)
{
    header_ = std::make_unique<Header>(*this);
    body_ = std::make_unique<Body>(*this);
    scenes_view_ = std::make_unique<Scenes>(*this);
    header_clip_.addAndMakeVisible(*header_);
    body_clip_.addAndMakeVisible(*body_);
    scene_clip_.addAndMakeVisible(*scenes_view_);
    addAndMakeVisible(header_clip_);
    addAndMakeVisible(body_clip_);
    addAndMakeVisible(scene_clip_);

    add_.setTooltip("Adds an Audio or MIDI Track, a Group, a Return or a Scene");
    add_.setMouseClickGrabsKeyboardFocus(false);
    add_.onClick = [this] {
        juce::PopupMenu menu;
        add_menu_items(menu);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&add_));
    };
    addAndMakeVisible(add_);

    hbar_.setTitle("Tracks");
    vbar_.setTitle("Scenes");
    hbar_.setAutoHide(false);
    hbar_.addListener(this);
    vbar_.setAutoHide(false);
    vbar_.addListener(this);
    addChildComponent(hbar_);
    addChildComponent(vbar_);

    message_.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
    message_.setTitle("Message");
    addAndMakeVisible(message_);

    setWantsKeyboardFocus(true);
    shared_.add(*this);
    sync_structure();
    startTimerHz(refreshes_per_second);
}

GridView::~GridView()
{
    stopTimer();
    shared_.remove(*this);
    hbar_.removeListener(this);
    vbar_.removeListener(this);
}

int GridView::view_width() const
{
    return std::max(0, getWidth() - layout::side_width);
}

juce::Colour GridView::colour_of(const engine::Colour& colour)
{
    return {colour.red, colour.green, colour.blue};
}

juce::Rectangle<int> GridView::slot_bounds(std::size_t column, std::size_t scene)
{
    return {layout::column_x(column), layout::row_y(scene), layout::column_width,
            layout::slot_height};
}

std::optional<juce::Rectangle<int>> GridView::bounds_of(Cell cell) const
{
    const auto column = column_of(cell.track);
    return column ? std::optional(slot_bounds(*column, cell.scene)) : std::nullopt;
}

std::vector<std::size_t> GridView::columns() const
{
    auto shown = model_.shown_tracks();
    shown.resize(std::min(shown.size(), tracks_.size()));
    return shown;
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
    const auto scene = layout::row_at(point.y, scenes_shown());
    if (!track || !scene || model_.is_return(*track)) {
        return std::nullopt;
    }
    return Cell{*track, *scene};
}

std::optional<std::size_t> GridView::track_at(int x) const
{
    const auto shown = columns();
    const auto column = layout::column_at(x, shown.size());
    return column ? std::optional(shown[*column]) : std::nullopt;
}

std::optional<layout::ColumnPoint> GridView::track_point(int x) const
{
    const auto shown = columns();
    auto point = layout::column_point(x, shown.size());
    if (point) {
        point->column = shown.at(point->column);
    }
    return point;
}

std::optional<std::size_t> GridView::scene_at(int y) const
{
    return layout::row_at(y, scenes_shown());
}

juce::Point<int> GridView::body_point(juce::Point<int> point) const
{
    // From this view's coordinates to the scrolled content's.
    return {point.x - body_clip_.getX() + scroll_x(), point.y - body_clip_.getY() + scroll_y_};
}

void GridView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
}

void GridView::resized()
{
    update_layout();
}

void GridView::update_layout()
{
    const int view_w = view_width();
    const int body_h = std::max(0, getHeight() - header_height - layout::scrollbar_width - message_height);
    header_clip_.setBounds(0, 0, view_w, header_height);
    body_clip_.setBounds(0, header_height, view_w, body_h);
    scene_clip_.setBounds(view_w + layout::margin, header_height, layout::column_width, body_h);
    add_.setBounds(view_w + layout::margin, header_top, layout::column_width,
                   name_height + layout::gap + stop_height);
    hbar_.setBounds(0, header_height + body_h, view_w, layout::scrollbar_width);
    vbar_.setBounds(getWidth() - layout::scrollbar_width - 1, header_height,
                    layout::scrollbar_width, body_h);
    message_.setBounds(getLocalBounds().reduced(layout::margin, 0).removeFromBottom(message_height));

    const int content_w = layout::content_width(tracks_.size());
    const int content_h = layout::content_height(scenes_.size());
    header_->setSize(content_w, header_height);
    body_->setSize(content_w, content_h);
    scenes_view_->setSize(layout::column_width, content_h);
    const auto x_of = [this](engine::TrackId track) {
        const auto column = std::ranges::find(tracks_, track) - tracks_.begin();
        return layout::column_x(static_cast<std::size_t>(column));
    };
    for (const auto& [track, button] : stop_buttons_) {
        button->setBounds(x_of(track), header_top + name_height + layout::gap,
                          layout::column_width, stop_height);
    }
    for (const auto& [group, button] : fold_buttons_) {
        button->setBounds(x_of(group), header_top, fold_width, name_height);
    }

    scroll_y_ = layout::clamp_scroll(scroll_y_, content_h, body_h);
    shared_.set_x(layout::clamp_scroll(shared_.x(), content_w, view_w));
    hbar_.setRangeLimits(0.0, static_cast<double>(std::max(content_w, view_w)));
    hbar_.setVisible(content_w > view_w);
    vbar_.setRangeLimits(0.0, static_cast<double>(std::max(content_h, body_h)));
    vbar_.setVisible(content_h > body_h);
    apply_scroll();
}

void GridView::apply_scroll()
{
    const int view_w = view_width();
    // Whoever set the shared position, it is held to what the columns allow.
    const int clamped = layout::clamp_scroll(scroll_x(), layout::content_width(tracks_.size()), view_w);
    if (clamped != scroll_x()) {
        shared_.set_x(clamped); // comes back here
        return;
    }
    const int body_h = body_clip_.getHeight();
    header_->setTopLeftPosition(-scroll_x(), 0);
    body_->setTopLeftPosition(-scroll_x(), -scroll_y_);
    scenes_view_->setTopLeftPosition(0, -scroll_y_);
    hbar_.setCurrentRange(scroll_x(), view_w, juce::dontSendNotification);
    vbar_.setCurrentRange(scroll_y_, body_h, juce::dontSendNotification);
    if (editor_) {
        if (const auto bounds = rename_bounds()) {
            editor_->setBounds(*bounds);
        }
    }
    repaint();
}

void GridView::scroll_moved()
{
    apply_scroll();
}

void GridView::scrollBarMoved(juce::ScrollBar* bar, double new_start)
{
    if (bar == &hbar_) {
        shared_.set_x(layout::clamp_scroll(static_cast<int>(new_start),
                                            layout::content_width(tracks_.size()), view_width()));
    } else {
        scroll_y_ = layout::clamp_scroll(static_cast<int>(new_start),
                                          layout::content_height(scenes_.size()),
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
        shared_.set_x(layout::clamp_scroll(scroll_x() + step, layout::content_width(tracks_.size()),
                                            view_width()));
    } else {
        scroll_y_ = layout::clamp_scroll(scroll_y_ + step, layout::content_height(scenes_.size()),
                                          body_clip_.getHeight());
        apply_scroll();
    }
}

void GridView::reveal_track(std::size_t track)
{
    const auto column = column_of(track);
    if (!column) {
        return; // it is in a folded Group
    }
    const int x = layout::column_x(*column);
    shared_.set_x(layout::clamp_scroll(
        layout::scroll_to_reveal(scroll_x(), view_width(), x - layout::margin,
                                 x + layout::column_width + layout::gap),
        layout::content_width(tracks_.size()), view_width()));
}

void GridView::reveal_scene(std::size_t scene)
{
    scroll_y_ = layout::clamp_scroll(
        layout::scroll_to_reveal(scroll_y_, body_clip_.getHeight(), layout::row_y(scene),
                                 layout::row_y(scene) + layout::slot_height + layout::gap),
        layout::content_height(scenes_.size()), body_clip_.getHeight());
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
            button->setTitle("Stop " + text_of(model_.track_name(*track)));
        }
    }
    for (const auto& [id, button] : fold_buttons_) {
        if (const auto track = model_.track_position(id)) {
            button->show(text_of(model_.track_name(*track)), model_.is_folded(*track));
        }
    }
}

void GridView::sync_structure()
{
    std::vector<engine::TrackId> tracks;
    for (const std::size_t track : model_.shown_tracks()) {
        tracks.push_back(model_.track_id(track));
    }
    const auto scenes = model_.scene_ids();
    if (tracks == tracks_ && scenes == scenes_) {
        return;
    }
    model_.select_shown();
    // The buttons stay with their tracks; new columns get theirs, gone ones lose them.
    std::vector<std::pair<engine::TrackId, std::unique_ptr<FoldButton>>> folds;
    std::vector<std::pair<engine::TrackId, std::unique_ptr<juce::TextButton>>> buttons;
    for (const engine::TrackId id : tracks) {
        const std::size_t track = model_.track_position(id).value();
        if (model_.is_return(track)) {
            continue; // it plays no clips to stop
        }
        const bool group = model_.is_group(track);
        if (group) {
            folds.emplace_back(id, take_fold_button(id));
        }
        const auto old = std::ranges::find(stop_buttons_, id, &decltype(stop_buttons_)::value_type::first);
        if (old != stop_buttons_.end()) {
            buttons.push_back(std::move(*old));
            continue;
        }
        auto button = std::make_unique<juce::TextButton>("Stop");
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
    const auto columns = this->columns();
    for (std::size_t column = 0; column < columns.size(); ++column) {
        for (std::size_t scene = 0; scene < scenes_shown(); ++scene) {
            const auto bounds = slot_bounds(column, scene);
            if (!bounds.intersects(sight)) {
                continue;
            }
            SeenSlot one{bounds, model_.slot(columns[column], scene),
                         slot_selected && selection.track == columns[column]
                             && selection.scene == scene};
            // Its bar moves by whole pixels.
            one.slot.progress = std::floor(one.slot.progress * bounds.getWidth());
            seen.push_back(std::move(one));
        }
    }
    return seen;
}

void GridView::repaint_changed()
{
    // Once a second all the same, should anything have been missed here.
    const bool all = drag_.active || ++ticks_ % refreshes_per_second == 0;
    const juce::uint32 blink = juce::Time::getMillisecondCounter() / pending_blink_ms;
    const bool blinks = std::exchange(seen_blink_, blink) != blink;
    const auto compare = [all, blinks](juce::Component& pane, auto& seen, auto now, auto pending) {
        if (all || seen.size() != now.size()) {
            pane.repaint();
        } else {
            for (std::size_t n = 0; n < now.size(); ++n) {
                if (seen[n] != now[n] || (blinks && pending(now[n]))) {
                    pane.repaint(seen[n].bounds.getUnion(now[n].bounds).expanded(1));
                }
            }
        }
        seen = std::move(now);
    };
    const auto part_pending = [](const PaintedPart& part) { return part.pending; };
    // The bars of the Groups are above the names, and go from one to the next.
    if (auto tracks = header_->painted_parts(); all || tracks != seen_tracks_) {
        header_->repaint();
        seen_tracks_ = std::move(tracks);
    }
    compare(*scenes_view_, seen_scenes_, scenes_view_->painted_parts(), part_pending);
    compare(*body_, seen_slots_, visible_slots(), [](const SeenSlot& one) { return one.slot.pending; });
}

void GridView::drag_scroll()
{
    if (!drag_.active) {
        return;
    }
    const auto local = drag_.pointer - body_clip_.getPosition();
    if (drag_.kind == Drag::Kind::track || drag_.kind == Drag::Kind::clip) {
        const int step = layout::edge_scroll_step(local.x, body_clip_.getWidth());
        if (step != 0) {
            shared_.set_x(layout::clamp_scroll(scroll_x() + step, layout::content_width(tracks_.size()),
                                                view_width()));
        }
    }
    if (drag_.kind == Drag::Kind::scene || drag_.kind == Drag::Kind::clip) {
        const int step = layout::edge_scroll_step(local.y, body_clip_.getHeight());
        if (step != 0) {
            scroll_y_ = layout::clamp_scroll(scroll_y_ + step, layout::content_height(scenes_.size()),
                                              body_clip_.getHeight());
            apply_scroll();
        }
    }
}

// ---- Dragging ----------------------------------------------------------------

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
            model_.drop_track(*from, track_point(point.x));
            if (const auto to = model_.track_position(drag.track)) {
                reveal_track(*to);
            }
        }
        break;
    }
    case Drag::Kind::scene: {
        const auto from = model_.scene_position(drag.scene);
        const std::size_t to = layout::row_drop_index(point.y, scenes_shown());
        if (from && *from != to) {
            model_.move_scene(*from, to);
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
            drag.copy ? model_.copy_clip(*track, *scene, target->track, target->scene)
                      : model_.move_clip(*track, *scene, target->track, target->scene);
        show_message(problem);
        if (problem.empty()) {
            model_.select_slot(target->track, target->scene);
        }
        break;
    }
    case Drag::Kind::none:
        break;
    }
    edited();
}

// ---- Menus ---------------------------------------------------------------------

void GridView::add_menu_items(juce::PopupMenu& menu)
{
    juce::Component::SafePointer<GridView> self(this);
    menu.addItem("Add Audio Track", [self] {
        if (self != nullptr) {
            const auto position = self->model_.add_audio_track();
            self->model_.select_track(position);
            self->edited();
            self->reveal_track(position);
        }
    });
    menu.addItem("Add MIDI Track", [self] {
        if (self != nullptr) {
            const auto position = self->model_.add_midi_track();
            self->model_.select_track(position);
            self->edited();
            self->reveal_track(position);
        }
    });
    menu.addItem("Add Group", [self] {
        if (self != nullptr) {
            const auto position = self->model_.add_group();
            self->model_.select_track(position);
            self->edited();
            self->reveal_track(position);
        }
    });
    menu.addItem("Add Return", [self] {
        if (self != nullptr) {
            const auto position = self->model_.add_return();
            self->model_.select_track(position);
            self->edited();
            self->reveal_track(position);
        }
    });
    menu.addItem("Add Scene", [self] {
        if (self != nullptr) {
            const auto position = self->model_.add_scene();
            self->model_.select_scene(position);
            self->edited();
            self->reveal_scene(position);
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

void GridView::add_colour_menu(juce::PopupMenu& menu, std::optional<engine::Colour> current,
                               std::function<void(std::optional<engine::Colour>)> choose)
{
    juce::PopupMenu colours;
    colours.addItem("Default", true, !current.has_value(), [choose] { choose(std::nullopt); });
    for (const NamedColour& named : colour_choices()) {
        juce::PopupMenu::Item item(juce::String(named.name));
        item.setColour(colour_of(named.colour))
            .setTicked(current == named.colour)
            .setAction([choose, colour = named.colour] { choose(colour); });
        colours.addItem(item);
    }
    menu.addSubMenu("Colour", colours);
}

void GridView::show_selection_menu()
{
    juce::PopupMenu menu;
    populate_menu(menu);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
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
        menu.addSeparator();
        menu.addItem("Group tracks", model_.can_group(), false,
                     with_selection(&GridView::group_selected));
        menu.addItem("Ungroup tracks", model_.can_ungroup(), false,
                     with_selection(&GridView::ungroup_selected));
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
                         const auto copy = view.model_.duplicate_track(track);
                         view.model_.select_track(copy);
                         view.edited();
                         view.reveal_track(copy);
                     }));
        menu.addItem("Delete track", with_track(id, [](GridView& view, std::size_t track) {
                         view.model_.remove_track(track);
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
                         view.reveal_scene(scene - 1);
                     }));
        menu.addItem("Move down", selected.scene + 1 < scenes_shown(), false,
                     with_scene(id, [](GridView& view, std::size_t scene) {
                         view.model_.move_scene(scene, scene + 1);
                         view.reveal_scene(scene + 1);
                     }));
        menu.addItem("Duplicate Scene", with_scene(id, [](GridView& view, std::size_t scene) {
                         const auto copy = view.model_.duplicate_scene(scene);
                         view.model_.select_scene(copy);
                         view.edited();
                         view.reveal_scene(copy);
                     }));
        menu.addItem("Delete Scene", with_scene(id, [](GridView& view, std::size_t scene) {
                         view.model_.remove_scene(scene);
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
        if (filled) {
            menu.addItem("Launch", with_slot(track, scene, [](GridView& view, Cell cell) {
                             view.model_.launch(cell.track, cell.scene);
                         }));
            if (model_.slot(selected.track, selected.scene).pending) {
                menu.addItem("Cancel launch", with_slot(track, scene, [](GridView& view, Cell cell) {
                                 view.model_.cancel_launch(cell.track);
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
            menu.addItem("Delete clip", with_slot(track, scene, [](GridView& view, Cell cell) {
                             view.model_.remove_clip(cell.track, cell.scene);
                         }));
            menu.addSeparator();
        }
        if (model_.is_group(selected.track)) {
            // It has no clips (GRP-3), but launches those of its tracks (GRP-6).
            menu.addItem("Launch", with_slot(track, scene, [](GridView& view, Cell cell) {
                             view.model_.launch(cell.track, cell.scene);
                         }));
            if (model_.slot(selected.track, selected.scene).pending) {
                menu.addItem("Cancel launch", with_slot(track, scene, [](GridView& view, Cell cell) {
                                 view.model_.cancel_launch(cell.track);
                             }));
            }
            break;
        }
        if (!filled) {
            const bool marked = model_.slot(selected.track, selected.scene).stop_mark;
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
    (void)model_.delete_selection();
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
        show_message("There is no empty Slot below this clip to copy it into.");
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

void GridView::launch_selected()
{
    (void)model_.launch_selection();
    reveal_selected_scene();
}

void GridView::press_launch_selected()
{
    (void)model_.press_launch_selection();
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

void GridView::show_message(const std::string& message)
{
    message_.setText(juce::String(message), juce::dontSendNotification);
}

// ---- Renaming ---------------------------------------------------------------------

std::optional<juce::Rectangle<int>> GridView::rename_bounds() const
{
    switch (rename_.kind) {
    case RenameTarget::Kind::none:
        return std::nullopt;
    case RenameTarget::Kind::track: {
        const auto track = model_.track_position(rename_.track);
        const auto column = track ? column_of(*track) : std::nullopt;
        if (!column) {
            return std::nullopt;
        }
        return juce::Rectangle<int>(layout::column_x(*column), header_top, layout::column_width,
                                    name_height)
            .translated(header_clip_.getX() - scroll_x(), header_clip_.getY());
    }
    case RenameTarget::Kind::scene: {
        const auto scene = model_.scene_position(rename_.scene);
        if (!scene) {
            return std::nullopt;
        }
        return juce::Rectangle<int>(0, layout::row_y(*scene), layout::column_width,
                                    layout::slot_height)
            .translated(scene_clip_.getX(), scene_clip_.getY() - scroll_y_);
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
                track && scene && !name.empty() && model_.slot(*track, *scene).filled) {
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

bool GridView::isInterestedInFileDrag(const juce::StringArray& files)
{
    return files.size() == 1;
}

void GridView::filesDropped(const juce::StringArray& files, int x, int y)
{
    if (files.size() != 1 || !body_clip_.getBounds().contains(x, y)) {
        return;
    }
    if (const auto cell = cell_at(body_point({x, y}))) {
        import(*cell, juce::File(files[0]));
    }
}

} // namespace evenflow::app
