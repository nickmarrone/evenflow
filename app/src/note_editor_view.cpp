// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_editor_view.hpp"
#include "note_line.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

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
// What of a note is left to chance, in words.
juce::String odds_of(const NoteEditorModel::NoteBox& note)
{
    juce::String odds;
    if (note.chance < engine::MidiNote::max_chance) {
        odds << ", " << int{note.chance} << " %";
    }
    if (note.velocity_spread > 0) {
        odds << ", velocity +" << int{note.velocity_spread};
    }
    if (note.repeats > 1) {
        odds << ", " << int{note.repeats} << " times";
    }
    if (note.group != 0) {
        odds << ", group " << int{note.group};
    }
    return odds;
}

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

NoteEditorView::NoteEditorView(NoteEditorModel& model, ClipModel& clips)
    : model_(model), clips_(clips)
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
    fold_.setTitle("Fold");
    fold_.setTooltip("Which pitches have a row: all, those of the clip's notes, or those of its "
                     "scale.");
    (void)fold_.offer({"All pitches", "Used", "Scale"}, 1);
    fold_.on_choice = [this] {
        model_.set_fold(static_cast<NoteEditorModel::Fold>(fold_.getSelectedId() - 1));
        repaint();
    };
    addAndMakeVisible(fold_);
    behind_.setTooltip("Show the notes of the clips that play at the same time, in grey behind "
                       "these.");
    behind_.onClick = [this] {
        model_.show_behind(behind_.getToggleState());
        refresh();
    };
    addAndMakeVisible(behind_);
    update_toolbar();
}

NoteEditorView::~NoteEditorView() = default;

void NoteEditorView::add_edit(juce::PopupMenu& menu, const juce::String& name, bool enabled,
                              bool ticked, Edit edit)
{
    menu.addItem(name, enabled, ticked,
                 [self = juce::Component::SafePointer<NoteEditorView>(this),
                  target = model_.view().target, edit = std::move(edit)] {
                     if (self != nullptr) {
                         self->apply(edit(self->model_, target));
                     }
                 });
}

void NoteEditorView::add_transforms(juce::PopupMenu& menu, juce::Point<int> at)
{
    using Model = NoteEditorModel;
    using Target = Model::Target;
    const auto add = [this](juce::PopupMenu& to, const juce::String& name, Edit edit) {
        add_edit(to, name, true, false, std::move(edit));
    };
    add(menu, "An Octave Up", [](Model& m, const Target& t) { return m.transpose(t, 12); });
    add(menu, "An Octave Down", [](Model& m, const Target& t) { return m.transpose(t, -12); });
    const bool scale = model_.view().scale.has_value();
    add_edit(menu, "A Step of the Scale Up", scale, false,
             [](Model& m, const Target& t) { return m.transpose_in_scale(t, 1); });
    add_edit(menu, "A Step of the Scale Down", scale, false,
             [](Model& m, const Target& t) { return m.transpose_in_scale(t, -1); });
    add_edit(menu, "Fit to Scale", scale, false,
             [](Model& m, const Target& t) { return m.fit_to_scale(t); });
    menu.addSeparator();
    add(menu, "Upside Down", [](Model& m, const Target& t) { return m.turn_over(t); });
    if (const auto pitch = model_.pitch_at(at.y)) {
        add(menu, "Upside Down around " + juce::String(pitch_name(*pitch)),
            [pitch](Model& m, const Target& t) { return m.turn_over(t, pitch); });
    }
    add(menu, "Reverse", [](Model& m, const Target& t) { return m.reverse(t); });
    add(menu, "Twice as Long", [](Model& m, const Target& t) { return m.stretch(t, 2, 1); });
    add(menu, "Half as Long", [](Model& m, const Target& t) { return m.stretch(t, 1, 2); });
    menu.addSeparator();
    add(menu, "Legato", [](Model& m, const Target& t) { return m.make_legato(t); });
    juce::PopupMenu expression;
    for (const double tolerance : {0.01, 0.02, 0.05}) {
        add(expression, "Thin within " + juce::String(juce::roundToInt(tolerance * 100.0)) + " %",
            [tolerance](Model& m, const Target& t) { return m.thin_expression(t, tolerance); });
    }
    add(expression, "Clear", [](Model& m, const Target& t) { return m.clear_expression(t); });
    menu.addSubMenu("Expression", expression, model_.has_expression());
    juce::PopupMenu lengths;
    for (const Model::Grid& grid : Model::grid_choices()) {
        if (const engine::Tick length = Model::step_of(grid); length > 0) {
            add(lengths, juce::String(Model::grid_name(grid)),
                [length](Model& m, const Target& t) { return m.set_lengths(t, length); });
        }
    }
    menu.addSubMenu("Lengths", lengths);
    juce::PopupMenu velocities;
    for (const int more : {10, -10}) {
        add(velocities, more > 0 ? "Harder by 10" : "Softer by 10",
            [more](Model& m, const Target& t) { return m.change_velocities(t, 100, more); });
    }
    for (const int percent : {50, 75, 125, 150, 200}) {
        add(velocities, "To " + juce::String(percent) + " %", [percent](Model& m, const Target& t) {
            return m.change_velocities(t, percent, 0);
        });
    }
    add(velocities, "In a Line from the First to the Last",
        [](Model& m, const Target& t) { return m.draw_velocities(t); });
    menu.addSubMenu("Velocities", velocities);
    menu.addSeparator();
    add(menu, "Notes to Clip", [](Model& m, const Target& t) { return m.notes_to_clip(t); });
}

void NoteEditorView::add_odds(juce::PopupMenu& menu)
{
    using Model = NoteEditorModel;
    using Target = Model::Target;
    const Model::Odds now = model_.odds();
    menu.addSectionHeader("Plays at a Pass");
    for (const int percent : {100, 90, 75, 50, 25, 10}) {
        add_edit(menu, juce::String(percent) + " %", true, now.chance == percent,
                 [percent](Model& m, const Target& t) { return m.set_chance(t, percent); });
    }
    menu.addSeparator();
    juce::PopupMenu spread;
    for (const int most : {0, 5, 10, 20, 40, 80, 127}) {
        add_edit(spread, most == 0 ? juce::String("None") : "Up to " + juce::String(most), true,
                 now.velocity_spread == most, [most](Model& m, const Target& t) {
                     return m.set_velocity_spread(t, most);
                 });
    }
    menu.addSubMenu("Velocity Spread", spread);
    juce::PopupMenu repeats;
    for (int times = 1; times <= engine::MidiNote::max_repeats; ++times) {
        add_edit(repeats, times == 1 ? juce::String("Once") : juce::String(times) + " Times", true,
                 now.repeats == times,
                 [times](Model& m, const Target& t) { return m.set_repeats(t, times); });
    }
    menu.addSubMenu("Repeats", repeats);
    menu.addSeparator();
    add_edit(menu, "Make a Chance Group", true, false,
             [](Model& m, const Target& t) { return m.group(t, true); });
    add_edit(menu, "Leave the Chance Group", now.grouped, false,
             [](Model& m, const Target& t) { return m.group(t, false); });
}

void NoteEditorView::add_scales(juce::PopupMenu& menu)
{
    using Model = NoteEditorModel;
    using Target = Model::Target;
    using engine::Scale;
    const std::optional<Scale> now = model_.view().scale;
    const auto offer = [&](juce::PopupMenu& to, const juce::String& name, bool ticked,
                           std::optional<Scale> scale) {
        add_edit(to, name, true, ticked,
                 [scale](Model& m, const Target& t) { return m.set_scale(t, scale); });
    };
    offer(menu, "None", !now, std::nullopt);
    const auto of_root = [&](std::uint8_t root) {
        Scale scale = now.value_or(Scale{.steps = engine::named_scales().front().steps});
        scale.root = root;
        return scale;
    };
    juce::PopupMenu roots;
    juce::PopupMenu own;
    for (int semitone = 0; semitone < Scale::pitches; ++semitone) {
        // Its name without the octave.
        const auto name = juce::String(pitch_name(60 + semitone)).retainCharacters("ABCDEFG#");
        const auto root = static_cast<std::uint8_t>(semitone);
        offer(roots, name, now && now->root == root, of_root(root));
        // Each pitch on its own; the last one of them stays.
        Scale other = of_root(now ? now->root : std::uint8_t{0});
        const int above = (semitone - other.root + Scale::pitches) % Scale::pitches;
        other.steps = static_cast<std::uint16_t>(other.steps ^ (1U << above));
        offer(own, name, now && now->has(semitone), other.valid() ? std::optional(other) : now);
    }
    menu.addSubMenu("Root", roots);
    menu.addSeparator();
    for (const engine::NamedScale& named : engine::named_scales()) {
        offer(menu, juce::String(std::string(named.name)), now && now->steps == named.steps,
              Scale{.root = now ? now->root : std::uint8_t{0}, .steps = named.steps});
    }
    menu.addSubMenu("Own Choice", own);
    menu.addSeparator();
    add_edit(menu, "For New Clips Too", true, now == model_.project_scale(),
             [now](Model& m, const Target&) { return m.set_project_scale(now); });
}

void NoteEditorView::show_tools_menu(juce::Point<int> at)
{
    using Quantize = NoteEditorModel::Quantize;
    using Humanize = NoteEditorModel::Humanize;
    const juce::Component::SafePointer<NoteEditorView> self(this);
    const auto target = model_.view().target;
    const bool any = model_.view().note_count > 0;
    // An item that does something with the notes.
    const auto add = [&](juce::PopupMenu& menu, const juce::String& name, auto act) {
        menu.addItem(name, any, false, [self, act] {
            if (self != nullptr) {
                self->apply(act(self->model_));
            }
        });
    };
    // One that says how that is done from now on.
    const auto choose = [&](juce::PopupMenu& menu, const juce::String& name, bool ticked,
                            auto act) {
        menu.addItem(name, true, ticked, [self, act] {
            if (self != nullptr) {
                act(self->model_);
            }
        });
    };
    const Quantize quantizing = model_.quantizing();
    const auto quantizes = [&](juce::PopupMenu& menu, const juce::String& name, Quantize how) {
        choose(menu, name, how == quantizing,
               [how](NoteEditorModel& model) { model.set_quantizing(how); });
    };
    // A menu of percentages, each of which is `value` of the settings.
    const auto percentages = [&](juce::PopupMenu& menu, const juce::String& name, int Quantize::* value,
                                 std::initializer_list<int> offered) {
        juce::PopupMenu choices;
        for (const int percent : offered) {
            Quantize how = quantizing;
            how.*value = percent;
            quantizes(choices, juce::String(percent) + " %", how);
        }
        menu.addSubMenu(name, choices);
    };

    juce::PopupMenu menu;
    const bool off = model_.all_off();
    add(menu, off ? "Switch On" : "Switch Off", [target, off](NoteEditorModel& model) {
        return model.switch_off(target, !off);
    });
    menu.addSeparator();
    add(menu, "Quantize to " + juce::String(NoteEditorModel::grid_name(quantizing.to)),
        [target](NoteEditorModel& model) { return model.quantize(target); });
    juce::PopupMenu how_to;
    juce::PopupMenu grids;
    for (const NoteEditorModel::Grid& grid : NoteEditorModel::quantize_grids()) {
        Quantize how = quantizing;
        how.to = grid;
        quantizes(grids, juce::String(NoteEditorModel::grid_name(grid)), how);
    }
    how_to.addSubMenu("Grid", grids);
    juce::PopupMenu moves;
    for (const auto& [name, starts, ends] :
         {std::tuple("Starts", true, false), std::tuple("Ends", false, true),
          std::tuple("Starts and Ends", true, true)}) {
        Quantize how = quantizing;
        how.starts = starts;
        how.ends = ends;
        quantizes(moves, name, how);
    }
    how_to.addSubMenu("Moves", moves);
    percentages(how_to, "Strength", &Quantize::strength, {100, 90, 80, 70, 60, 50, 40, 30, 20, 10});
    percentages(how_to, "Swing", &Quantize::swing, {50, 52, 54, 56, 58, 60, 62, 64, 67, 71, 75});
    percentages(how_to, "Leave Those Nearer Than", &Quantize::leave, {0, 5, 10, 15, 20, 30, 40});
    menu.addSubMenu("How to Quantize", how_to);

    const Humanize humanizing = model_.humanizing();
    add(menu, "Humanize", [target](NoteEditorModel& model) { return model.humanize(target); });
    juce::PopupMenu loosely;
    juce::PopupMenu starts;
    juce::PopupMenu velocities;
    for (const int most : {0, 2, 5, 10, 15, 20, 30}) {
        const auto humanizes = [&](juce::PopupMenu& choices, const juce::String& name,
                                   Humanize how) {
            choose(choices, name, how == humanizing,
                   [how](NoteEditorModel& model) { model.set_humanizing(how); });
        };
        humanizes(starts, juce::String(most) + " ms",
                  {.milliseconds = most, .velocities = humanizing.velocities});
        humanizes(velocities, juce::String(most),
                  {.milliseconds = humanizing.milliseconds, .velocities = most});
    }
    loosely.addSubMenu("Starts by up to", starts);
    loosely.addSubMenu("Velocities by up to", velocities);
    menu.addSubMenu("How to Humanize", loosely);

    menu.addSeparator();
    add(menu, "Split Here", [target, x = at.x](NoteEditorModel& model) {
        return model.split_at(target, x);
    });
    juce::PopupMenu parts;
    for (int count = 2; count <= NoteEditorModel::most_parts; ++count) {
        add(parts, juce::String(count) + " Parts", [target, count](NoteEditorModel& model) {
            return model.split_into(target, count);
        });
    }
    menu.addSubMenu("Split into", parts, any);
    add(menu, "Join", [target](NoteEditorModel& model) { return model.join(target); });
    juce::PopupMenu transform;
    add_transforms(transform, at);
    menu.addSubMenu("Transform", transform, any);
    juce::PopupMenu chance;
    add_odds(chance);
    menu.addSubMenu("Chance", chance, any);
    menu.addSeparator();
    juce::PopupMenu scale;
    add_scales(scale);
    menu.addSubMenu("Scale", scale);
    juce::PopupMenu fold;
    using Fold = NoteEditorModel::Fold;
    for (const auto& [name, rows] :
         {std::pair("All Pitches", Fold::none), std::pair("Pitches of the Clip", Fold::used),
          std::pair("Pitches of the Scale", Fold::scale)}) {
        fold.addItem(name, rows != Fold::scale || model_.view().scale, model_.fold() == rows,
                     [self, chosen = rows] {
                         if (self != nullptr) {
                             self->model_.set_fold(chosen);
                             self->repaint();
                         }
                     });
    }
    menu.addSubMenu("Show", fold);
    menu.addSeparator();
    if (on_edit_items) {
        on_edit_items(menu);
    }
    menu.addItem("Delete", model_.selected_count() > 0, false, [self, target] {
        if (self != nullptr) {
            self->apply(self->model_.delete_selected(target));
        }
    });
    const auto there = localPointToGlobal(at + notes_area().getPosition());
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withTargetScreenArea(
        juce::Rectangle<int>(there.x, there.y, 1, 1)));
}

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
    fold_.setItemEnabled(3, model_.view().scale.has_value());
    fold_.follow(static_cast<int>(model_.fold()) + 1);
    behind_.setToggleState(model_.shows_behind(), juce::dontSendNotification);
    const bool shown = model_.view().shown;
    velocity_field_.setVisible(shown);
    if (!velocity_field_.hasKeyboardFocus(true)) {
        const auto velocity = model_.selected_velocity();
        velocity_field_.setText(velocity ? juce::String(*velocity) : juce::String(),
                                juce::dontSendNotification);
        velocity_field_.setEnabled(model_.selected_count() > 0);
    }
}

juce::Rectangle<int> NoteEditorView::handles_area() const
{
    return {keyboard_width, toolbar_height + ruler_height, std::max(0, getWidth() - keyboard_width),
            RegionHandles::height};
}

void NoteEditorView::place_handles()
{
    const auto region = clips_.region(model_.view().target);
    if (!region) {
        return;
    }
    if (handles_.place({.start = model_.x_of(region->start),
                        .end = model_.x_of(region->end_or_limit()),
                        .loop_start = model_.x_of(region->loop_begin()),
                        .loop_end = model_.x_of(region->loop_begin() + region->loop_span()),
                        .loop = region->loop})) {
        repaint(handles_area());
    }
}

juce::Rectangle<int> NoteEditorView::notes_area() const
{
    const int top = handles_area().getBottom();
    return {keyboard_width, top, std::max(0, getWidth() - keyboard_width),
            std::max(0, getHeight() - top - free_ - lane_height_)};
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
    fold_.setBounds(velocity_field_.getRight() + 12, 0, 96, toolbar_height - 4);
    behind_.setBounds(fold_.getRight() + 12, 0, 76, toolbar_height - 4);
    repaint();
}

void NoteEditorView::refresh()
{
    if (model_.refresh()) {
        repaint();
    }
    if (auto behind = model_.notes_behind(); behind != notes_behind_) {
        notes_behind_ = std::move(behind);
        repaint();
    }
    if (auto heard = model_.heard_outlines(); heard != heard_) {
        heard_ = std::move(heard);
        repaint();
    }
    place_handles();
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
    const int x = behind_.getRight() + 12;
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
    handles_.paint(g, handles_area());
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
            // With a scale its pitches are the lighter rows, and the root is tinted.
            const bool dark = model_.view().scale ? !row.in_scale : row.black;
            g.setColour(dark ? black_row : white_row);
            g.fillRect(rect);
            if (row.root) {
                g.setColour(parts::to_juce(look::live).withAlpha(0.14F));
                g.fillRect(rect);
            }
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

    g.setColour(parts::to_juce(look::muted).withAlpha(0.45F));
    for (const auto& behind : notes_behind_) { // of other clips (NOTE-11)
        g.fillRect(to_juce(behind).withTrimmedBottom(1));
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
        g.setColour(note.off ? parts::to_juce(look::ground) : colour);
        g.fillRect(drawn);
        if (!note.off && note.chance < engine::MidiNote::max_chance) {
            // As high as its chance; above that it is dark.
            g.setColour(parts::to_juce(look::ground).withAlpha(0.6F));
            g.fillRect(drawn.withTrimmedBottom(drawn.getHeight() * note.chance
                                               / engine::MidiNote::max_chance));
        }
        g.setColour(parts::to_juce(look::well));
        for (int n = 1; n < note.repeats; ++n) {
            g.fillRect(drawn.getX() + drawn.getWidth() * n / note.repeats, drawn.getY(), 1,
                       drawn.getHeight());
        }
        if (note.group != 0) { // a cut corner
            const auto corner = drawn.toFloat();
            const float size = corner.getHeight() / 2.0F;
            juce::Path cut;
            cut.addTriangle(corner.getTopRight(), corner.getTopRight().translated(-size, 0.0F),
                            corner.getTopRight().translated(0.0F, size));
            g.fillPath(cut);
        }
        g.setColour(note.selected && !note.lifted ? selection_colour
                    : note.off                    ? colour
                                                  : parts::to_juce(look::well));
        g.drawRect(drawn, 1);
        if (note.off) { // struck through, as other things that are off are
            g.setColour(parts::to_juce(look::muted));
            const auto sign = drawn.withWidth(std::min(drawn.getWidth(), drawn.getHeight()))
                                  .reduced(2)
                                  .toFloat();
            g.drawLine({sign.getBottomLeft(), sign.getTopRight()}, 1.6F);
        }
    }
    // Over them all, as one goes through its neighbours (MPE-4).
    for (const auto& note : model_.visible_notes()) {
        if (note.curves.points(engine::NoteExpressionKind::bend).empty() || note.lifted) {
            continue;
        }
        const float middle = static_cast<float>(note.rect.y) + NoteEditorModel::row_height / 2.0F;
        const juce::Path bend = note_line(
            note.curves, engine::NoteExpressionKind::bend, note.length,
            [&](engine::Tick tick) { return static_cast<float>(model_.x_of(note.start + tick)); },
            [middle](double semitones) {
                return middle - static_cast<float>(semitones) * NoteEditorModel::row_height;
            });
        g.setColour(parts::to_juce(look::well));
        g.strokePath(bend, juce::PathStrokeType(3.5F));
        g.setColour(note.selected ? selection_colour : parts::to_juce(look::ink));
        g.strokePath(bend, juce::PathStrokeType(1.5F));
    }
    g.setColour(selection_colour);
    for (const auto& heard : heard_) { // over the notes: they may be hardly beside them
        g.drawRect(to_juce(heard).withTrimmedBottom(1), 1);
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
        const int height = model_.lane_bar_height(note, area.getHeight() - 2);
        auto colour = note_colour(model_.view().colour, note.velocity, note.silent);
        g.setColour(note.lifted ? colour.withAlpha(0.25f)
                    : note.selected ? colour.brighter(0.4f)
                                    : colour);
        g.fillRect(x, area.getBottom() - height, width, height);
    }
    // The strip at the left says what the lane is.
    g.setColour(parts::to_juce(look::muted));
    g.setFont(parts::font(look::smallest_text));
    g.drawText(model_.lane() == NoteEditorModel::Lane::chance ? "Chance" : "Velocity", 0,
               area.getY() + 1, keyboard_width - 4, 16,
               juce::Justification::centredRight);
}

void NoteEditorView::paint_keys(juce::Graphics& g, juce::Rectangle<int> clip)
{
    const juce::Rectangle<int> strip(0, notes_area().getY(), keyboard_width,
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
            g.setColour(parts::to_juce(row.black ? look::ink : look::ink_on_light));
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
                         .bounds = key.getIntersection(keys),
                         .on = row.in_scale});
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
    handles_.add_parts(parts, handles_area());
    parts.push_back({.role = "notes", .name = "Notes", .value = {}, .bounds = notes});
    if (!lane.isEmpty()) {
        parts.push_back({.role = "lane", .name = model_.lane() == NoteEditorModel::Lane::chance ? "Chances" : "Velocities",
                         .value = {},
                         .bounds = lane});
    }
    const auto beats = [](engine::Tick ticks) {
        return juce::String(static_cast<double>(ticks)
                                / static_cast<double>(engine::ticks_per_quarter_note),
                            2);
    };
    for (const auto& behind : notes_behind_) {
        const auto pitch = model_.pitch_at(std::max(behind.y, 0));
        parts.push_back(
            {.role = "behind",
             .name = pitch ? juce::String(pitch_name(*pitch)) + " at " + beats(model_.tick_at(behind.x))
                           : juce::String(),
             .value = {},
             .bounds = to_juce(behind).translated(notes.getX(), notes.getY()).getIntersection(notes)});
    }
    for (const auto& heard : heard_) {
        const auto pitch = model_.pitch_at(std::max(heard.y, 0));
        parts.push_back(
            {.role = "heard",
             .name = pitch ? juce::String(pitch_name(*pitch)) + " at " + beats(model_.tick_at(heard.x))
                           : juce::String(),
             .value = {},
             .bounds = to_juce(heard).translated(notes.getX(), notes.getY()).getIntersection(notes)});
    }
    for (const auto& note : model_.visible_notes()) {
        // What it plays, and where: "C4 at 1.00", in beats.
        const auto name =
            juce::String(pitch_name(note.pitch)) + " at " + beats(note.start);
        const juce::String velocity(int{note.velocity});
        const int height = model_.lane_bar_height(note, lane.getHeight() - 2);
        const int width = std::max(2, std::min(note.rect.width, 6));
        parts.push_back(
            {.role = "note",
             .name = name,
             .value = velocity + " for " + beats(note.length) + odds_of(note)
                       + (note.off ? ", off" : ""),
             .bounds = to_juce(note.rect).translated(notes.getX(), notes.getY()).getIntersection(notes),
             .selected = note.selected});
        const bool chances = model_.lane() == NoteEditorModel::Lane::chance;
        parts.push_back({.role = chances ? "chance" : "velocity",
                         .name = name,
                         .value = chances ? juce::String(int{note.chance}) : velocity,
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
    const auto target = model_.view().target;
    const auto at = in_notes(event);
    handles_.release();
    if (event.mods.isPopupMenu()) {
        if (!model_.view().shown || !notes_area().contains(event.getPosition())) {
            return;
        }
        // On a note that is not selected, the menu is for it alone.
        if (model_.hit_at(at.x, at.y) != NoteEditorModel::Hit::none) {
            apply(model_.press(target, at.x, at.y, false));
            (void)model_.cancel();
        }
        show_tools_menu(at);
        return;
    }
    if (lane_area().contains(event.getPosition())) {
        // A press that takes no handle starts no gesture; the drag then does nothing.
        apply(model_.press_lane(target, at.x, at.y, lane_area().getHeight()));
        return;
    }
    if (handles_.press(clips_, target, event.getPosition(), handles_area(), model_.tick_at(at.x))) {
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
    if (handles_.dragging()) {
        if (event.mouseWasDraggedSinceMouseDown()) {
            const bool free = event.mods.isAltDown() || !model_.snap();
            std::string refused = handles_.drag(clips_, model_.tick_at(at.x), free ? 0 : model_.grid_step());
            (void)model_.refresh();
            place_handles();
            repaint();
            if (on_message) {
                on_message(std::move(refused));
            }
        }
        return;
    }
    apply(model_.drag(at.x, at.y, event.mods.isCtrlDown() || event.mods.isCommandDown(),
                      event.mods.isAltDown()));
}

void NoteEditorView::mouseUp(const juce::MouseEvent& event)
{
    const auto at = in_notes(event);
    if (handles_.dragging()) {
        handles_.release();
        return;
    }
    apply(model_.release(at.x, at.y, event.mods.isCtrlDown() || event.mods.isCommandDown(),
                         event.mods.isAltDown()));
}

void NoteEditorView::mouseMove(const juce::MouseEvent& event)
{
    const auto at = in_notes(event);
    const auto hit = notes_area().contains(event.getPosition()) ? model_.hit_at(at.x, at.y)
                                                                : NoteEditorModel::Hit::none;
    if (const auto edge = handles_.edge_at(event.getPosition(), handles_area())) {
        setMouseCursor(RegionHandles::cursor_over(*edge));
        return;
    }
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
    if (is_menu_key(key)) {
        show_tools_menu(focus_within()->getCentre() - notes_area().getPosition());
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
