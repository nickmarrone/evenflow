// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_editor_view.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::app {

namespace {

constexpr int grid_name_width = 62;
constexpr int velocity_name_width = 54;

constexpr double wheel_notches_per_delta = 6.0;

const juce::Colour white_row = parts::to_juce(look::panel);
const juce::Colour black_row = parts::to_juce(look::ground);
const juce::Colour bar_line = parts::to_juce(look::edge);
const juce::Colour beat_line = parts::to_juce(look::line);
const juce::Colour step_line = parts::to_juce(look::field);
const juce::Colour selection_colour = parts::to_juce(look::ink);

// A note has its clip's colour, brighter the harder it is (MID-27).
juce::Colour note_colour(std::optional<engine::Colour> clip, int velocity, bool silent)
{
    const double level = 0.35 + 0.65 * velocity / 127.0;
    const auto colour =
        parts::to_juce(look::mix(look::field, clip.value_or(look::muted), level));
    return silent ? parts::to_juce(look::muted).withAlpha(0.45f) : colour;
}

juce::Rectangle<int> to_juce(const NoteEditorModel::Rect& rect)
{
    return {rect.x, rect.y, rect.width, rect.height};
}

} // namespace

NoteEditorView::NoteEditorView(NoteEditorModel& model) : model_(model)
{
    // Takes the focus on a click (see the class comment), but not by Tab.
    setWantsKeyboardFocus(true);
    setMouseClickGrabsKeyboardFocus(true);
    setTooltip("Double-click empty space to add a note, a note to delete it. Ctrl-click the "
               "ruler to play from there. Drag to select, "
               "move (hold Ctrl to copy) or, at a note's edge, resize. Shift-click adds to the "
               "selection. Hold Alt to ignore the grid. Drag a handle in the velocity lane, or "
               "Shift+Alt-drag a note, to change velocity. The wheel scrolls pitch, Shift and "
               "the wheel scroll time, Ctrl and the wheel zoom.");

    grid_button_.setTitle("Grid step");
    velocity_field_.setTitle("Velocity");
    grid_button_.setTooltip("The grid step: follow the zoom, or 1/1 to 1/64, straight or triplet.");
    grid_button_.onClick = [this] { show_grid_menu(); };
    addAndMakeVisible(grid_button_);
    snap_button_.setTooltip("Snap moves, resizes and new notes to the grid. Hold Alt to ignore it "
                            "for one gesture.");
    snap_button_.setToggleState(model_.snap(), juce::dontSendNotification);
    snap_button_.onClick = [this] { model_.set_snap(snap_button_.getToggleState()); };
    addAndMakeVisible(snap_button_);
    preview_button_.setTooltip("Play notes through the track's instrument or MIDI output as they "
                               "are added, clicked, moved or given a velocity.");
    preview_button_.setToggleState(model_.preview(), juce::dontSendNotification);
    preview_button_.onClick = [this] { model_.set_preview(preview_button_.getToggleState()); };
    addAndMakeVisible(preview_button_);

    velocity_field_.setTooltip("The selected notes' velocity, 1 to 127. Type a value and press "
                               "Return to set them.");
    velocity_field_.setInputRestrictions(3, "0123456789");
    velocity_field_.setSelectAllWhenFocused(true);
    velocity_field_.setJustification(juce::Justification::centred);
    velocity_field_.setTextToShowWhenEmpty("vel", parts::to_juce(look::muted));
    velocity_field_.onReturnKey = [this] { apply_velocity_text(); };
    velocity_field_.onEscapeKey = [this] {
        update_toolbar();
        grabKeyboardFocus();
    };
    addAndMakeVisible(velocity_field_);
    update_toolbar();
}

NoteEditorView::~NoteEditorView() = default;

void NoteEditorView::show_grid_menu()
{
    juce::PopupMenu menu;
    const auto choices = NoteEditorModel::grid_choices();
    for (std::size_t index = 0; index < choices.size(); ++index) {
        menu.addItem(static_cast<int>(index) + 1,
                     juce::String(NoteEditorModel::grid_name(choices[index])),
                     true, choices[index] == model_.grid());
        if (index == 0) {
            menu.addSeparator();
        }
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&grid_button_),
                       [safe = juce::Component::SafePointer<NoteEditorView>(this),
                        choices](int chosen) {
                           if (safe == nullptr || chosen <= 0) {
                               return;
                           }
                           (void)safe->model_.set_grid(choices.at(static_cast<std::size_t>(chosen - 1)));
                           safe->update_toolbar();
                           safe->repaint();
                       });
}

void NoteEditorView::apply_velocity_text()
{
    const int value = velocity_field_.getText().getIntValue();
    if (velocity_field_.isEmpty() || value < 1 || value > 127) {
        if (on_message) {
            on_message("Velocity is a number from 1 to 127.");
        }
        update_toolbar();
        return;
    }
    apply(model_.set_velocity(model_.view().target, value));
    update_toolbar();
    grabKeyboardFocus();
}

void NoteEditorView::update_toolbar()
{
    grid_button_.setButtonText(juce::String(NoteEditorModel::grid_name(model_.grid())));
    snap_button_.setToggleState(model_.snap(), juce::dontSendNotification);
    preview_button_.setToggleState(model_.preview(), juce::dontSendNotification);
    if (const juce::String selection(model_.selection_text()); selection != selection_text_) {
        selection_text_ = selection;
        repaint(selection_area());
    }
    const bool shown = model_.view().shown;
    velocity_field_.setVisible(shown);
    if (!velocity_field_.hasKeyboardFocus(true)) {
        const auto velocity = model_.selected_velocity();
        velocity_field_.setText(velocity ? juce::String(*velocity) : juce::String(),
                                juce::dontSendNotification);
        velocity_field_.setEnabled(model_.selected_count() > 0);
    }
}

juce::Rectangle<int> NoteEditorView::notes_area() const
{
    return {keyboard_width, toolbar_height + ruler_height, std::max(0, getWidth() - keyboard_width),
            std::max(0, getHeight() - toolbar_height - ruler_height - free_ - lane_height_)};
}

juce::Rectangle<int> NoteEditorView::lane_area() const
{
    const auto notes = notes_area();
    return {notes.getX(), notes.getBottom() + free_, notes.getWidth(),
            std::min(lane_height_, getHeight())};
}

void NoteEditorView::set_under(int free, int velocities)
{
    if (free != free_ || velocities != lane_height_) {
        free_ = free;
        lane_height_ = velocities;
        resized();
    }
}

void NoteEditorView::resized()
{
    const auto area = notes_area();
    model_.set_size(area.getWidth(), area.getHeight());
    grid_button_.setBounds(grid_name_width, 0, 104, toolbar_height - 4);
    snap_button_.setBounds(grid_button_.getRight() + 12, 0, 66, toolbar_height - 4);
    preview_button_.setBounds(snap_button_.getRight() + 12, 0, 84, toolbar_height - 4);
    velocity_field_.setBounds(preview_button_.getRight() + 12 + velocity_name_width, 0, 42,
                              toolbar_height - 4);
    repaint();
}

void NoteEditorView::refresh()
{
    if (model_.refresh()) {
        repaint();
    }
    const auto playing = model_.playing_x();
    if (playing != playing_x_) {
        const auto notes = notes_area();
        for (const auto& x : {playing, playing_x_}) {
            if (x) {
                repaint(notes.withX(notes.getX() + *x - 1).withWidth(4));
            }
        }
        playing_x_ = playing;
    }
    update_toolbar();
}

juce::Rectangle<int> NoteEditorView::selection_area() const
{
    const int x = velocity_field_.getRight() + 12;
    return {x, 0, std::max(0, getWidth() - x), toolbar_height - 4};
}

// ---- Drawing -----------------------------------------------------------------------

void NoteEditorView::paint(juce::Graphics& g)
{
    const auto clip = g.getClipBounds();
    g.setColour(parts::to_juce(look::well));
    g.fillRect(getLocalBounds().withTrimmedTop(toolbar_height));
    if (!model_.view().shown) {
        return;
    }
    g.setFont(parts::font());
    g.setColour(parts::to_juce(look::muted));
    g.drawText("Grid step", 0, 0, grid_name_width, toolbar_height - 4,
               juce::Justification::centredLeft, false);
    g.drawText("Velocity", velocity_field_.getX() - velocity_name_width, 0, velocity_name_width,
               toolbar_height - 4, juce::Justification::centredLeft, false);
    g.setColour(parts::to_juce(look::ink));
    g.drawText(selection_text_, selection_area(), juce::Justification::centredLeft, true);
    paint_ruler(g, clip);
    paint_keys(g, clip);
    paint_notes(g, clip);
    paint_lane(g, clip);
}

void NoteEditorView::paint_notes(juce::Graphics& g, juce::Rectangle<int> clip)
{
    const auto area = notes_area();
    const auto visible = clip.getIntersection(area);
    if (visible.isEmpty()) {
        return;
    }
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(area);
    g.setOrigin(area.getPosition());
    const auto local = visible.translated(-area.getX(), -area.getY());

    for (const auto& row : model_.key_rows()) {
        const juce::Rectangle<int> rect(0, row.y, area.getWidth(), NoteEditorModel::row_height);
        if (rect.intersects(local)) {
            g.setColour(row.black ? black_row : white_row);
            g.fillRect(rect);
            if (row.pitch % 12 == 0) {
                g.setColour(step_line);
                g.fillRect(0, row.y + NoteEditorModel::row_height - 1, area.getWidth(), 1);
            }
        }
    }

    // Past the clip's end nothing plays; the part that does not play is dimmed.
    const int end = std::clamp(model_.clip_end_x(), 0, area.getWidth());
    g.setColour(parts::dim());
    g.fillRect(end, 0, area.getWidth() - end, area.getHeight());
    const int from = std::clamp(model_.region_start_x(), 0, end);
    const int to = std::clamp(model_.region_end_x(), from, end);
    g.setColour(parts::dim());
    g.fillRect(0, 0, from, area.getHeight());
    g.fillRect(to, 0, end - to, area.getHeight());

    for (const auto& line : model_.grid_lines()) {
        if (line.x >= local.getX() && line.x <= local.getRight()) {
            g.setColour(line.kind == NoteEditorModel::GridLine::Kind::bar    ? bar_line
                        : line.kind == NoteEditorModel::GridLine::Kind::beat ? beat_line
                                                                              : step_line);
            g.fillRect(line.x, 0, 1, area.getHeight());
        }
    }

    for (const auto& note : model_.visible_notes()) {
        const auto rect = to_juce(note.rect);
        if (!rect.intersects(local)) {
            continue;
        }
        const auto drawn = rect.withTrimmedBottom(1).withWidth(std::max(2, rect.getWidth()));
        auto colour = note_colour(model_.view().colour, note.velocity, note.silent);
        if (note.lifted) {
            colour = colour.withAlpha(0.25f); // it is somewhere else while the drag lasts
        } else if (note.selected) {
            colour = colour.brighter(0.4f);
        }
        g.setColour(colour);
        g.fillRect(drawn);
        g.setColour(note.selected && !note.lifted ? selection_colour
                                                  : parts::to_juce(look::well));
        g.drawRect(drawn, 1);
    }

    // Where the notes of a drag would land.
    for (const auto& note : model_.landing_notes()) {
        const auto drawn = to_juce(note.rect).withTrimmedBottom(1);
        const auto shown = drawn.withWidth(std::max(2, drawn.getWidth()));
        g.setColour(note_colour(model_.view().colour, note.velocity, note.silent).withAlpha(0.7f));
        g.fillRect(shown);
        g.setColour(selection_colour);
        g.drawRect(shown, 2);
    }
    if (playing_x_ && *playing_x_ >= 0 && *playing_x_ < area.getWidth()) {
        g.setColour(parts::to_juce(look::live));
        g.fillRect(*playing_x_, 0, 2, area.getHeight());
    }
    if (const auto rubber = model_.selection_rect()) {
        const auto rect = to_juce(*rubber);
        g.setColour(selection_colour.withAlpha(0.15f));
        g.fillRect(rect);
        g.setColour(selection_colour);
        g.drawRect(rect, 1);
    }
}

void NoteEditorView::paint_lane(juce::Graphics& g, juce::Rectangle<int> clip)
{
    const auto area = lane_area();
    const auto visible = clip.getIntersection(area);
    if (visible.isEmpty()) {
        return;
    }
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(area);
    g.setColour(parts::to_juce(look::well));
    g.fillRect(area);
    g.setColour(step_line);
    g.fillRect(area.withHeight(1));

    for (const auto& note : model_.visible_notes()) {
        const int x = area.getX() + note.rect.x;
        const int width = std::max(2, std::min(note.rect.width, 6));
        if (x + width < visible.getX() || x > visible.getRight()) {
            continue;
        }
        const int height = NoteEditorModel::velocity_bar_height(note.velocity, area.getHeight() - 2);
        auto colour = note_colour(model_.view().colour, note.velocity, note.silent);
        g.setColour(note.lifted ? colour.withAlpha(0.25f)
                    : note.selected ? colour.brighter(0.4f)
                                    : colour);
        g.fillRect(x, area.getBottom() - height, width, height);
    }
    // The strip at the left says what the lane is.
    g.setColour(parts::to_juce(look::muted));
    g.setFont(parts::font(look::smallest_text));
    g.drawText("Velocity", 0, area.getY() + 1, keyboard_width - 4, 16,
               juce::Justification::centredRight);
}

void NoteEditorView::paint_keys(juce::Graphics& g, juce::Rectangle<int> clip)
{
    const juce::Rectangle<int> strip(0, toolbar_height + ruler_height, keyboard_width,
                                     notes_area().getHeight());
    if (!clip.intersects(strip)) {
        return;
    }
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(strip);
    g.setOrigin(strip.getPosition());
    g.setFont(parts::font(look::smallest_text));
    for (const auto& row : model_.key_rows()) {
        const juce::Rectangle<int> key(0, row.y, keyboard_width, NoteEditorModel::row_height);
        g.setColour(row.black ? parts::to_juce(look::well) : parts::to_juce(look::ink));
        g.fillRect(key.withTrimmedBottom(1));
        if (!row.label.empty()) {
            g.setColour(parts::to_juce(look::ink_on_light));
            g.drawText(juce::String(row.label), key.withTrimmedRight(3),
                       juce::Justification::centredRight);
        }
    }
}

void NoteEditorView::paint_ruler(juce::Graphics& g, juce::Rectangle<int> clip)
{
    const juce::Rectangle<int> ruler(keyboard_width, toolbar_height, notes_area().getWidth(),
                                     ruler_height);
    if (!clip.intersects(ruler)) {
        return;
    }
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(ruler);
    g.setOrigin(0, toolbar_height);
    g.setFont(parts::font(look::smallest_text));
    for (const auto& line : model_.grid_lines()) {
        if (line.kind == NoteEditorModel::GridLine::Kind::step) {
            continue;
        }
        const int x = keyboard_width + line.x;
        const bool bar = line.kind == NoteEditorModel::GridLine::Kind::bar;
        g.setColour(bar ? bar_line : beat_line);
        g.fillRect(x, bar ? 0 : ruler_height / 2, 1, bar ? ruler_height : ruler_height / 2);
        if (!line.label.empty()) {
            g.setColour(bar ? parts::to_juce(look::ink) : parts::to_juce(look::muted));
            g.drawText(juce::String(line.label), x + 3, 0, 48, ruler_height,
                       juce::Justification::centredLeft);
        }
    }
}

std::vector<PaintedPart> NoteEditorView::painted_parts() const
{
    if (!model_.view().shown) {
        return {};
    }
    std::vector<PaintedPart> parts;
    const auto notes = notes_area();
    const auto lane = lane_area();
    const juce::Rectangle<int> keys(0, notes.getY(), keyboard_width, notes.getHeight());
    for (const auto& row : model_.key_rows()) {
        const auto key = juce::Rectangle<int>(0, notes.getY() + row.y, keyboard_width,
                                              NoteEditorModel::row_height);
        parts.push_back({.role = "key",
                         .name = juce::String(pitch_name(row.pitch)),
                         .value = juce::String(row.label),
                         .bounds = key.getIntersection(keys)});
    }
    for (const auto& line : model_.grid_lines()) {
        if (!line.label.empty()) {
            parts.push_back({.role = "time",
                             .name = juce::String(line.label),
                             .value = {},
                             .bounds = {notes.getX() + line.x, toolbar_height, 1, ruler_height}});
        }
    }
    if (selection_text_.isNotEmpty()) {
        parts.push_back({.role = "text",
                         .name = "Notes chosen",
                         .value = selection_text_,
                         .bounds = selection_area()});
    }
    if (playing_x_) {
        parts.push_back({.role = "marker",
                         .name = "Playing",
                         .value = juce::String(*playing_x_),
                         .bounds = notes.withX(notes.getX() + *playing_x_).withWidth(2)
                                       .getIntersection(notes)});
    }
    parts.push_back({.role = "time",
                     .name = "Ruler",
                     .value = {},
                     .bounds = {notes.getX(), toolbar_height, notes.getWidth(), ruler_height}});
    parts.push_back({.role = "notes", .name = "Notes", .value = {}, .bounds = notes});
    if (!lane.isEmpty()) {
        parts.push_back({.role = "lane", .name = "Velocities", .value = {}, .bounds = lane});
    }
    const auto beats = [](engine::Tick ticks) {
        return juce::String(static_cast<double>(ticks)
                                / static_cast<double>(engine::ticks_per_quarter_note),
                            2);
    };
    for (const auto& note : model_.visible_notes()) {
        // What it plays, and where: "C4 at 1.00", in beats.
        const auto name =
            juce::String(pitch_name(note.pitch)) + " at " + beats(note.start);
        const juce::String velocity(int{note.velocity});
        const int height = NoteEditorModel::velocity_bar_height(note.velocity, lane.getHeight() - 2);
        const int width = std::max(2, std::min(note.rect.width, 6));
        parts.push_back(
            {.role = "note",
             .name = name,
             .value = velocity + " for " + beats(note.length),
             .bounds = to_juce(note.rect).translated(notes.getX(), notes.getY()).getIntersection(notes),
             .selected = note.selected});
        parts.push_back({.role = "velocity",
                         .name = name,
                         .value = velocity,
                         .bounds = juce::Rectangle<int>(notes.getX() + note.rect.x,
                                                        lane.getBottom() - height, width, height)
                                       .getIntersection(lane),
                         .selected = note.selected});
    }
    return parts;
}

// ---- The mouse ----------------------------------------------------------------------

juce::Point<int> NoteEditorView::in_notes(const juce::MouseEvent& event) const
{
    return event.getPosition() - notes_area().getPosition();
}

void NoteEditorView::apply(const NoteEditorModel::Result& result)
{
    if (result.dirty) {
        // A gesture can change anything it passes over, and an edit the notes
        // and their lane; the notes and lane are all there is to redraw.
        const auto area = notes_area();
        repaint(area);
        repaint(lane_area());
    }
    // The model has seen its own edit: the timer's refresh need not repaint it all.
    (void)model_.refresh();
    update_toolbar();
    if (on_message) {
        on_message(result.message);
    }
}

void NoteEditorView::mouseDown(const juce::MouseEvent& event)
{
    // The focus has gone to the editor by now: see the class comment.
    if (event.mods.isPopupMenu()) {
        return;
    }
    const auto target = model_.view().target;
    const auto at = in_notes(event);
    if (lane_area().contains(event.getPosition())) {
        // A press that takes no handle starts no gesture; the drag then does nothing.
        apply(model_.press_lane(target, at.x, at.y, lane_area().getHeight()));
        return;
    }
    if (!notes_area().contains(event.getPosition())) {
        const juce::Rectangle<int> ruler(keyboard_width, toolbar_height, notes_area().getWidth(),
                                         ruler_height);
        if (ruler.contains(event.getPosition()) && event.mods.isCommandDown()) {
            apply(model_.play_from(target, at.x, event.mods.isAltDown()));
        }
        return;
    }
    if (event.mods.isAltDown() && event.mods.isShiftDown()) {
        // Velocity by dragging the note itself (MID-27): Shift+Alt.
        apply(model_.press_note_velocity(target, at.x, at.y));
        return;
    }
    apply(model_.press(target, at.x, at.y, event.mods.isShiftDown()));
}

void NoteEditorView::mouseDrag(const juce::MouseEvent& event)
{
    const auto at = in_notes(event);
    apply(model_.drag(at.x, at.y, event.mods.isCtrlDown() || event.mods.isCommandDown(),
                      event.mods.isAltDown()));
}

void NoteEditorView::mouseUp(const juce::MouseEvent& event)
{
    const auto at = in_notes(event);
    apply(model_.release(at.x, at.y, event.mods.isCtrlDown() || event.mods.isCommandDown(),
                         event.mods.isAltDown()));
}

void NoteEditorView::mouseMove(const juce::MouseEvent& event)
{
    const auto at = in_notes(event);
    const auto hit = notes_area().contains(event.getPosition()) ? model_.hit_at(at.x, at.y)
                                                                : NoteEditorModel::Hit::none;
    setMouseCursor(hit == NoteEditorModel::Hit::left_edge || hit == NoteEditorModel::Hit::right_edge
                       ? juce::MouseCursor::LeftRightResizeCursor
                       : juce::MouseCursor::NormalCursor);
}

bool NoteEditorView::keyPressed(const juce::KeyPress& key)
{
    const auto target = model_.view().target;
    const auto mods = key.getModifiers();
    const bool plain = !mods.isAnyModifierKeyDown();
    const bool shift_only = mods.isShiftDown() && !mods.isCtrlDown() && !mods.isCommandDown()
                            && !mods.isAltDown();
    if (!model_.view().shown) {
        return false;
    }
    if (key == juce::KeyPress('a', juce::ModifierKeys::commandModifier, 0)) {
        apply(model_.select_all(target));
        return true;
    }
    if (key == juce::KeyPress::escapeKey) {
        // A drag in progress is called off; if there is none, the selection goes.
        if (model_.cancel()) {
            repaint();
        } else {
            apply(model_.clear_selection(target));
        }
        return true;
    }
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) {
        // Always ours while the editor has the focus: the clip is the Grid's.
        apply(model_.delete_selected(target));
        return true;
    }
    const auto way = arrow_of(key);
    if (way || key.isKeyCode(juce::KeyPress::returnKey)) {
        key_mouse::keys_went();
    }
    if (way && (mods == juce::ModifierKeys(juce::ModifierKeys::commandModifier)
                || (plain && model_.selected_count() == 0))) {
        apply(model_.select_next(target, way->x < 0 || way->y > 0));
        return true;
    }
    if (way && way->x != 0 && mods == juce::ModifierKeys(juce::ModifierKeys::altModifier)) {
        apply(model_.lengthen(target, way->x));
        return true;
    }
    if (key == juce::KeyPress(juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier, 0)) {
        apply(model_.add_next(target));
        return true;
    }
    if (key == juce::KeyPress(juce::KeyPress::returnKey, juce::ModifierKeys::altModifier, 0)) {
        if (const auto part = focus_within(); part && model_.selected_count() > 0) {
            const auto result = model_.play_from(target, part->getX() - notes_area().getX(), false);
            apply(result);
        }
        return true;
    }
    if (mods.isCommandDown()) {
        const juce::juce_wchar typed = key.getTextCharacter();
        const bool closer = typed == '+' || typed == '=' || key.isKeyCode('=') || key.isKeyCode('+');
        if (closer || typed == '-' || key.isKeyCode('-')) {
            if (model_.wheel(closer ? 1.0 : -1.0, false, true, notes_area().getWidth() / 2)) {
                repaint();
            }
            return true;
        }
    }
    if ((plain || shift_only) && model_.selected_count() > 0) {
        const int octave = shift_only ? 12 : 1;
        if (key.getKeyCode() == juce::KeyPress::leftKey) {
            apply(model_.nudge(target, -1, 0));
            return true;
        }
        if (key.getKeyCode() == juce::KeyPress::rightKey) {
            apply(model_.nudge(target, 1, 0));
            return true;
        }
        if (key.getKeyCode() == juce::KeyPress::upKey) {
            apply(model_.nudge(target, 0, octave));
            return true;
        }
        if (key.getKeyCode() == juce::KeyPress::downKey) {
            apply(model_.nudge(target, 0, -octave));
            return true;
        }
    }
    return false;
}

std::optional<juce::Rectangle<int>> NoteEditorView::focus_within() const
{
    for (const PaintedPart& part : painted_parts()) {
        if (part.selected && part.role == "note" && !part.bounds.isEmpty()) {
            return part.bounds;
        }
    }
    return notes_area();
}

std::unique_ptr<juce::AccessibilityHandler> NoteEditorView::createAccessibilityHandler()
{
    return handler_for_parts(*this, [this] { return selection_text_; });
}

void NoteEditorView::mouseDoubleClick(const juce::MouseEvent& event)
{
    const auto area = notes_area();
    if (!area.contains(event.getPosition())) {
        return;
    }
    // The presses of the double-click were not a gesture.
    (void)model_.cancel();
    const auto result = model_.double_click(model_.view().target, event.x - area.getX(),
                                            event.y - area.getY(), event.mods.isAltDown());
    if (result.dirty) {
        // The note's place, and its bar in the lane under it.
        const auto dirty = to_juce(*result.dirty).expanded(1).translated(area.getX(), area.getY());
        repaint(dirty.getIntersection(area));
        repaint(dirty.getX(), lane_area().getY(), dirty.getWidth(), lane_area().getHeight());
    }
    (void)model_.refresh();
    if (on_message) {
        on_message(result.message);
    }
}

void NoteEditorView::mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    const auto area = notes_area();
    const bool zoom = event.mods.isCtrlDown() || event.mods.isCommandDown();
    const bool across = event.mods.isShiftDown() || std::abs(wheel.deltaX) > std::abs(wheel.deltaY);
    const float moved = across && !event.mods.isShiftDown() ? wheel.deltaX : wheel.deltaY;
    const double delta = static_cast<double>(moved) * wheel_notches_per_delta;
    if (model_.wheel(delta, across, zoom, event.x - area.getX())) {
        repaint();
    }
}

} // namespace evenflow::app
