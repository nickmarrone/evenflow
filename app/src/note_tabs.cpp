// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_tabs.hpp"

#include "groove_removal.hpp"
#include "keyboard_focus.hpp"
#include "modulated_control.hpp"
#include "parts.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>

namespace evenflow::app {
namespace {

// On its face and for a screen reader.
void name_button(juce::Button& button, const juce::String& name)
{
    button.setButtonText(name);
    button.setTitle(name);
}

constexpr int columns = 3;
constexpr int column_gap = 16;
constexpr int heading_height = 20;
constexpr int row_height = 26;
constexpr int cell_height = 30;
constexpr int tab_width = 54;
constexpr int groove_name_width = 54;
constexpr int amount_now_width = 52;
constexpr int left_near = 20; // what "Leave near ones" leaves, in per cent of a step

ControlSpec whole(double least, double most, double usual, const char* unit = "")
{
    return {.min = least, .max = most, .default_value = usual, .unit = unit, .decimals = 0};
}

ControlSpec pitch(double usual)
{
    ControlSpec spec = whole(0, engine::MidiNote::max_pitch, usual);
    spec.notes = true;
    return spec;
}

// Without its octave.
juce::String name_of_pitch(int semitone)
{
    return juce::String(pitch_name(60 + semitone)).retainCharacters("ABCDEFG#");
}

juce::StringArray names_of(const std::vector<NoteEditorModel::Grid>& grids)
{
    juce::StringArray names;
    for (const auto& grid : grids) {
        names.add(juce::String(NoteEditorModel::grid_name(grid)));
    }
    return names;
}

// The grids that notes are made on: 1/1 to 1/64, straight and triplet.
const std::vector<NoteEditorModel::Grid>& steps()
{
    static const std::vector<NoteEditorModel::Grid> all = [] {
        std::vector<NoteEditorModel::Grid> found;
        for (const auto& grid : NoteEditorModel::grid_choices()) {
            if (NoteEditorModel::step_of(grid) > 0) {
                found.push_back(grid);
            }
        }
        return found;
    }();
    return all;
}

std::vector<int> steps_in(const juce::String& text)
{
    std::vector<int> on;
    for (const auto& each : juce::StringArray::fromTokens(text, " ,-", "")) {
        if (const int step = each.getIntValue(); step >= 1 && step <= 21 && on.size() < 32) {
            on.push_back(step);
        }
    }
    return on;
}

juce::String text_of(const std::vector<int>& on)
{
    juce::StringArray all;
    for (const int each : on) {
        all.add(juce::String(each));
    }
    return all.joinIntoString(" ");
}

} // namespace

NoteTabs::NoteTabs(NoteEditorModel& model, ModulationModel& modulation)
    : model_(model), modulation_(modulation),
      timing_("Timing", whole(engine::GrooveUse::least_amount, engine::GrooveUse::most_amount, 100, "%")),
      groove_velocity_("Velocity", whole(engine::GrooveUse::least_amount,
                                         engine::GrooveUse::most_amount, 100, "%")),
      first_("Quantize first", whole(0, 100, 0, "%")),
      random_("Random", whole(0, 100, 0, "%")),
      amount_("Groove amount", whole(0, 130, 100, "%")),
      strength_("Strength", whole(0, 100, 100, "%")),
      swing_("Swing", whole(50, 75, 50, "%")),
      starts_("Starts", whole(0, 30, 10, "ms")),
      velocities_("Velocities", whole(0, 30, 10)),
      chance_("Chance", whole(0, engine::MidiNote::max_chance, engine::MidiNote::max_chance, "%")),
      repeats_("Repeats", whole(1, engine::MidiNote::max_repeats, 1)),
      spread_("Velocity spread", whole(0, engine::MidiNote::max_velocity, 0))
{
    setInterceptsMouseClicks(false, true);
    constexpr std::pair<const char*, const char*> names[] = {
        {"Clip", "The clip's own settings"},
        {"Scale", "The clip's scale, and moving notes in it"},
        {"Groove", "How far off the grid its notes are heard"},
        {"Tools", "What works on the selected notes, or on all"},
        {"Make", "Make a rhythm, a line or chords"}};
    for (std::size_t n = 0; n < tabs_.size(); ++n) {
        juce::TextButton& tab = tabs_[n];
        tab.setButtonText(names[n].first);
        tab.setTitle(names[n].first + juce::String(" page"));
        tab.setTooltip(names[n].second);
        tab.setConnectedEdges((n > 0 ? juce::Button::ConnectedOnLeft : 0)
                              | (n + 1 < tabs_.size() ? juce::Button::ConnectedOnRight : 0));
        tab.setToggleState(n == 0, juce::dontSendNotification);
        tab.onClick = [this, n] { show(static_cast<Page>(n)); };
        keep_focus_away(tab);
        addAndMakeVisible(tab);
    }

    // ---- Groove
    add(Page::groove, groove_, "Groove", "What moves the notes as they play. They stay where they are");
    groove_.on_open = [this] {
        grooves_ = model_.grooves().choices();
        juce::StringArray offered{"None"};
        for (const GroovesModel::Choice& each : grooves_) {
            offered.add(juce::String::fromUTF8(each.label().c_str()));
        }
        const engine::Groove* const its = model_.its_groove();
        const auto found = std::ranges::find_if(grooves_, [its](const GroovesModel::Choice& each) {
            return its != nullptr && each.is(*its);
        });
        (void)groove_.offer(offered, found == grooves_.end()
                                       ? 1
                                       : static_cast<int>(found - grooves_.begin()) + 2);
    };
    groove_.on_choice = [this] {
        const int chosen = groove_.getSelectedId() - 2;
        done(model_.set_groove(model_.view().target,
                               chosen >= 0 && chosen < static_cast<int>(grooves_.size())
                                   ? std::optional(grooves_[static_cast<std::size_t>(chosen)].groove)
                                   : std::nullopt));
    };
    using Use = engine::GrooveUse;
    add_cell(Page::groove, timing_, "Groove timing", "How much of its timing is heard; below 0 the other way",
             [this](int percent, Gesture gesture) { change_groove(&Use::timing, percent, gesture); });
    add_cell(Page::groove, groove_velocity_, "Groove velocity", "How much of its velocities is heard",
             [this](int percent, Gesture gesture) { change_groove(&Use::velocity, percent, gesture); });
    add_cell(Page::groove, first_, "Quantize first",
             "How much of the way to its steps the notes go before it",
             [this](int percent, Gesture gesture) { change_groove(&Use::quantize, percent, gesture); });
    add_cell(Page::groove, random_, "Groove random", "How much is left to chance each time",
             [this](int percent, Gesture gesture) { change_groove(&Use::random, percent, gesture); });
    add_button(Page::groove, write_, "Put the notes where they are heard, and take the groove away",
               [](Model& m, const Target& t) { return m.write_groove(t); });
    add_cell(Page::groove, amount_, "Groove amount", "Scales the timing of every clip's groove",
             [this](int percent, Gesture gesture) {
                 model_.grooves().set_amount(percent / 100.0, gesture);
                 refresh();
             });
    amount_.map_button().setTitle("Map Groove amount");
    amount_.map_button().setTooltip("Modulates the amount of groove with the CV picked");
    amount_.on_map = [this] {
        done({.message = modulation_.click(engine::GrooveAmountDestination{}), .dirty = {}});
    };
    amount_now_.setTitle("Groove amount now");
    amount_now_.setJustificationType(juce::Justification::centredRight);
    amount_.addChildComponent(amount_now_);
    add(Page::groove, take_, take_.getButtonText(),
        "Save how far this clip's notes are off a grid as a groove, for any clip");
    take_.onClick = [this] { ask_grid(); };
    add(Page::groove, remove_, remove_.getButtonText(),
        "Remove a groove that you have saved, or that came with this Project");
    remove_.onClick = [this] { ask_which_to_remove(); };

    // ---- Scale
    juce::StringArray roots;
    for (int semitone = 0; semitone < engine::Scale::pitches; ++semitone) {
        roots.add(name_of_pitch(semitone));
    }
    add_list(Page::scale, root_row_, root_, "Root", "The pitch that the scale begins on", roots,
             [this](int chosen) {
                 change_scale([chosen](engine::Scale& scale) {
                     scale.root = static_cast<std::uint8_t>(chosen);
                 });
             });
    juce::StringArray scales{"None"};
    for (const engine::NamedScale& named : engine::named_scales()) {
        scales.add(juce::String(std::string(named.name)));
    }
    add_list(Page::scale, scale_row_, scale_, "Scale",
             "The clip's scale. It helps to edit, and changes no sound", scales,
             [this](int chosen) {
                 if (chosen == 0) {
                     done(model_.set_scale(model_.view().target, std::nullopt));
                     return;
                 }
                 change_scale([chosen](engine::Scale& scale) {
                     scale.steps = engine::named_scales()[static_cast<std::size_t>(chosen - 1)].steps;
                 });
             });
    for (int semitone = 0; semitone < engine::Scale::pitches; ++semitone) {
        juce::TextButton& button = pitches_[static_cast<std::size_t>(semitone)];
        const juce::String name = name_of_pitch(semitone);
        button.setButtonText(name);
        add(Page::scale, button, name + " in the scale", "Whether the scale has this pitch");
        button.onClick = [this, semitone] {
            change_scale([semitone](engine::Scale& scale) {
                const int above =
                    (semitone - scale.root + engine::Scale::pitches) % engine::Scale::pitches;
                const auto steps = static_cast<std::uint16_t>(scale.steps ^ (1U << above));
                scale.steps = steps != 0 ? steps : scale.steps; // the last one stays
            });
        };
    }
    add_button(Page::scale, fit_, "Move notes beside the scale to its nearest pitch",
               [](Model& m, const Target& t) { return m.fit_to_scale(t); });
    add_button(Page::scale, for_new_, "New clips take over this scale",
               [](Model& m, const Target&) { return m.set_project_scale(m.view().scale); });
    add_button(Page::scale, octave_up_, "Move notes up by an octave",
               [](Model& m, const Target& t) { return m.transpose(t, 12); });
    add_button(Page::scale, octave_down_, "Move notes down by an octave",
               [](Model& m, const Target& t) { return m.transpose(t, -12); });
    add_button(Page::scale, step_up_, "Move notes up by a step of the scale",
               [](Model& m, const Target& t) { return m.transpose_in_scale(t, 1); });
    add_button(Page::scale, step_down_, "Move notes down by a step of the scale",
               [](Model& m, const Target& t) { return m.transpose_in_scale(t, -1); });

    // ---- Tools
    add_list(Page::tools, to_row_, to_, "Quantize to", "The steps that notes are moved to",
             names_of(Model::quantize_grids()), [this](int chosen) {
                 change_quantizing([chosen](Model::Quantize& how) {
                     how.to = Model::quantize_grids().at(static_cast<std::size_t>(chosen));
                 });
             });
    add_list(Page::tools, moves_row_, moves_, "Quantize moves", "What of a note is moved",
             {"Starts", "Ends", "Both"}, [this](int chosen) {
                 change_quantizing([chosen](Model::Quantize& how) {
                     how.starts = chosen != 1;
                     how.ends = chosen != 0;
                 });
             });
    add_cell(Page::tools, strength_, "Quantize strength", "How much of the way notes are moved",
             [this](int value, Gesture) {
                 change_quantizing([value](Model::Quantize& how) { how.strength = value; });
             });
    add_cell(Page::tools, swing_, "Quantize swing", "Where every second step is",
             [this](int value, Gesture) {
                 change_quantizing([value](Model::Quantize& how) { how.swing = value; });
             });
    add(Page::tools, near_, "Leave near ones", "Leave notes that are near a step where they are");
    near_.onClick = [this] {
        change_quantizing([this](Model::Quantize& how) {
            how.leave = near_.getToggleState() ? left_near : 0;
        });
    };
    add_button(Page::tools, quantize_, "Move notes to the steps",
               [](Model& m, const Target& t) { return m.quantize(t); });
    add_cell(Page::tools, starts_, "Humanize starts", "How far notes are moved at most",
             [this](int value, Gesture) {
                 Model::Humanize how = model_.humanizing();
                 how.milliseconds = value;
                 model_.set_humanizing(how);
             });
    add_cell(Page::tools, velocities_, "Humanize velocities", "How much velocities change at most",
             [this](int value, Gesture) {
                 Model::Humanize how = model_.humanizing();
                 how.velocities = value;
                 model_.set_humanizing(how);
             });
    add_button(Page::tools, humanize_, "Move starts and velocities a little, at random",
               [](Model& m, const Target& t) { return m.humanize(t); });
    add_cell(Page::tools, chance_, "Chance", "How often notes play",
             [this](int value, Gesture drag) {
                 done(model_.set_chance(model_.view().target, value, drag));
             });
    add_cell(Page::tools, repeats_, "Repeats", "How often notes are struck within their length",
             [this](int value, Gesture drag) {
                 done(model_.set_repeats(model_.view().target, value, drag));
             });
    add_cell(Page::tools, spread_, "Velocity spread", "What is added to velocities at random, at most",
             [this](int value, Gesture drag) {
                 done(model_.set_velocity_spread(model_.view().target, value, drag));
             });
    add_button(Page::tools, split_, "Split notes into two",
               [](Model& m, const Target& t) { return m.split_into(t, 2); });
    add_button(Page::tools, join_, "Join notes of a pitch",
               [](Model& m, const Target& t) { return m.join(t); });
    add_button(Page::tools, legato_, "Make each note last until the next begins",
               [](Model& m, const Target& t) { return m.make_legato(t); });
    add_button(Page::tools, reverse_, "Turn notes, or the whole clip, round in time",
               [](Model& m, const Target& t) { return m.reverse(t); });
    add_button(Page::tools, turn_over_, "Turn notes upside down",
               [](Model& m, const Target& t) { return m.turn_over(t); });
    add_button(Page::tools, twice_, "Make notes, or the whole clip, twice as long",
               [](Model& m, const Target& t) { return m.stretch(t, 2, 1); });
    add_button(Page::tools, half_, "Make notes, or the whole clip, half as long",
               [](Model& m, const Target& t) { return m.stretch(t, 1, 2); });
    add_button(Page::tools, switch_off_, "Leave notes in the clip without sounding, or let them "
                                         "sound again",
               [](Model& m, const Target& t) { return m.switch_off(t, !m.all_off()); });
    add_button(Page::tools, group_, "Of the notes of a chance group one plays at each pass",
               [](Model& m, const Target& t) { return m.group(t, !m.odds().grouped); });
    add(Page::tools, lengths_, "Lengths", "Give notes a length");
    lengths_.onClick = [this] {
        juce::PopupMenu menu;
        for (const Model::Grid& grid : steps()) {
            menu.addItem(juce::String(Model::grid_name(grid)),
                         [self = juce::Component::SafePointer<NoteTabs>(this),
                          target = model_.view().target, length = Model::step_of(grid)] {
                             if (self != nullptr) {
                                 self->done(self->model_.set_lengths(target, length));
                             }
                         });
        }
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&lengths_));
    };

    // ---- Make
    const auto add_maker = [this](Maker& maker, const char* name, engine::Tick& step,
                                  const juce::String& tooltip,
                                  Model::Result (Model::*make)(const Target&)) {
        maker.name = name;
        add_list(Page::make, maker.step, maker.step, name + juce::String(" step"),
                 "How far apart its steps are", names_of(steps()), [&step](int chosen) {
                     step = Model::step_of(steps()[static_cast<std::size_t>(chosen)]);
                 });
        follow_.emplace_back([&maker, &step] {
            const auto found = std::ranges::find(steps(), step, &Model::step_of);
            maker.step.follow(static_cast<int>(found - steps().begin()) + 1);
        });
        maker.make.setButtonText("Make " + juce::String(name).toLowerCase());
        add_button(Page::make, maker.make, tooltip + "; again for another try",
                   [make](Model& m, const Target& t) { return (m.*make)(t); });
    };
    const auto add_setting = [this](Maker& maker, const char* name, const ControlSpec& spec,
                                    const juce::String& tooltip, auto& setting) {
        ControlCell& cell =
            *maker.cells.emplace_back(std::make_unique<ControlCell>(name, spec));
        add_cell(Page::make, cell, maker.name + juce::String(" ") + juce::String(name).toLowerCase(),
                 tooltip, [&setting](int value, Gesture) {
                     setting = static_cast<std::remove_reference_t<decltype(setting)>>(value);
                 });
        follow_.emplace_back([&cell, &setting] { cell.follow(static_cast<double>(setting)); });
    };
    auto& [rhythm, line, chords] = makers_;
    auto& of_rhythm = model_.rhythm_settings;
    add_maker(rhythm, "Rhythm", of_rhythm.step, "Spread hits evenly over steps",
              &Model::make_rhythm);
    add_setting(rhythm, "Pitch", pitch(60), "The pitch of its notes", of_rhythm.pitch);
    add_setting(rhythm, "Hits", whole(0, engine::MakeRhythm::most_steps, 5), "How many notes",
                of_rhythm.hits);
    add_setting(rhythm, "Steps", whole(1, engine::MakeRhythm::most_steps, 16),
                "Over how many steps", of_rhythm.steps);
    add_setting(rhythm, "Offset", whole(0, engine::MakeRhythm::most_steps - 1, 0),
                "By how many steps it is turned", of_rhythm.offset);
    auto& of_line = model_.line_settings;
    add_maker(line, "Line", of_line.step, "Walk at random over the scale", &Model::make_line);
    add_setting(line, "From", pitch(60), "Its lowest pitch", of_line.low);
    add_setting(line, "To", pitch(72), "Its highest pitch", of_line.high);
    add_setting(line, "Leap", whole(1, 12, 2), "How many steps of the scale it goes at once, at most",
                of_line.leap);
    add_setting(line, "Rests", whole(0, 100, 20, "%"), "How many steps are without a note",
                of_line.rests);
    auto& of_chords = model_.chord_settings;
    add_maker(chords, "Chords", of_chords.step, "Put chords of the scale on a grid",
              &Model::make_chords);
    add_setting(chords, "Voices", whole(1, engine::MakeChords::most_voices, 3),
                "How many notes a chord has", of_chords.voices);
    add_setting(chords, "From", pitch(48), "The lowest root is not below this", of_chords.low);
    add(Page::make, chords.chords, "Chords on",
        "The steps of the scale that the chords stand on, one after the other, such as 1 5 6 4");
    chords.chords.setEditable(true, true, false);
    chords.chords.setColour(juce::Label::backgroundColourId, parts::to_juce(look::well));
    chords.chords.onTextChange = [&chords, &of_chords] {
        if (auto on = steps_in(chords.chords.getText()); !on.empty()) {
            of_chords.on = std::move(on);
        }
        chords.chords.setText(text_of(of_chords.on), juce::dontSendNotification);
    };
    chords.chords.setText(text_of(of_chords.on), juce::dontSendNotification);
    refresh();
}

// ---- Building it ---------------------------------------------------------------------

void NoteTabs::add(Page page, juce::Component& control, const juce::String& title,
                   const juce::String& tooltip)
{
    control.setTitle(title);
    if (auto* const with_tooltip = dynamic_cast<juce::SettableTooltipClient*>(&control)) {
        with_tooltip->setTooltip(tooltip);
    }
    if (auto* const button = dynamic_cast<juce::Button*>(&control)) {
        keep_focus_away(*button);
    }
    on_[static_cast<std::size_t>(page)].push_back(&control);
    addChildComponent(control);
}

void NoteTabs::add_button(Page page, juce::Button& button, const juce::String& tooltip,
                          std::function<Model::Result(Model&, const Target&)> edit)
{
    add(page, button, button.getButtonText(), tooltip);
    button.onClick = [this, edit = std::move(edit)] { done(edit(model_, model_.view().target)); };
}

void NoteTabs::add_list(Page page, juce::Component& shown, ChoiceBox& list,
                        const juce::String& title, const juce::String& tooltip,
                        const juce::StringArray& items, std::function<void(int)> choose)
{
    if (&shown != &list) {
        on_[static_cast<std::size_t>(page)].push_back(&shown);
        addChildComponent(shown);
        list.setTitle(title);
        list.setTooltip(tooltip);
    } else {
        add(page, list, title, tooltip);
    }
    (void)list.offer(items, 1);
    list.on_choice = [this, &list, choose = std::move(choose)] {
        if (list.getSelectedId() > 0) {
            choose(list.getSelectedId() - 1);
            refresh();
        }
    };
}

void NoteTabs::add_cell(Page page, ControlCell& cell, const juce::String& title,
                        const juce::String& tooltip, std::function<void(int, Gesture)> set)
{
    cell.slider().setTitle(title);
    cell.slider().setTooltip(tooltip + "; double-click for the default");
    cell.on_change = [&cell, set = std::move(set)] {
        set(juce::roundToInt(cell.slider().getValue()),
            cell.slider().isMouseButtonDown() ? cell.slider().gesture() : Gesture{});
    };
    on_[static_cast<std::size_t>(page)].push_back(&cell);
    addChildComponent(cell);
}

// ---- Editing --------------------------------------------------------------------------

void NoteTabs::done(const Model::Result& result)
{
    if (on_result) {
        on_result(result);
    }
    refresh();
}

void NoteTabs::change_scale(const std::function<void(engine::Scale&)>& change)
{
    engine::Scale scale = model_.view().scale.value_or(
        engine::Scale{.root = 0, .steps = engine::named_scales().front().steps});
    change(scale);
    done(model_.set_scale(model_.view().target, scale));
}

void NoteTabs::change_groove(int engine::GrooveUse::* amount, int percent, Gesture gesture)
{
    if (std::optional<engine::GrooveUse> use = model_.groove()) {
        (*use).*amount = percent;
        done(model_.change_groove(model_.view().target, *use, gesture));
    }
}

void NoteTabs::ask_grid()
{
    juce::PopupMenu menu;
    menu.addSectionHeader("Against the grid");
    for (const Model::Grid& grid : Model::quantize_grids()) {
        menu.addItem(juce::String(Model::grid_name(grid)),
                     [safe = juce::Component::SafePointer(this), grid,
                      target = model_.view().target] {
                         if (safe != nullptr) {
                             safe->done(safe->model_.take_groove(target, grid));
                         }
                     });
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(take_));
}

void NoteTabs::ask_which_to_remove()
{
    juce::PopupMenu menu;
    bool any = false;
    for (const GroovesModel::Choice& each : model_.grooves().choices()) {
        if (GroovesModel::can_remove(each)) {
            any = true;
            menu.addItem(juce::String::fromUTF8(each.label().c_str()),
                         [safe = juce::Component::SafePointer(this), each] {
                             if (safe != nullptr) {
                                 remove_groove(*safe, safe->model_.grooves(), each,
                                               [safe](std::string said) {
                                                   safe->done({.message = std::move(said),
                                                               .dirty = {}});
                                               });
                             }
                         });
        }
    }
    if (!any) {
        menu.addItem("None but those of Evenflow", false, false, [] {});
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(remove_));
}

void NoteTabs::show_amount()
{
    const ControlModulation moved =
        model_.grooves().amount_modulation().in_units([](double amount) { return amount * 100.0; });
    amount_.follow(moved.shown(model_.grooves().amount() * 100.0));
    amount_.show_sources(moved);
    const bool now = show_modulation(amount_.slider(), amount_now_, moved, [](double percent) {
        return juce::String(juce::roundToInt(percent)) + " %";
    });
    if (now) {
        amount_.keep(amount_now_.isVisible() ? amount_now_width : 0);
        resized();
    }
    amount_.offer_mapping(modulation_.mapping());
}

template <typename Change>
void NoteTabs::change_quantizing(Change&& change)
{
    Model::Quantize how = model_.quantizing();
    change(how);
    model_.set_quantizing(how);
    refresh();
}

// ---- Showing it -----------------------------------------------------------------------

void NoteTabs::show(Page page)
{
    page_ = page;
    for (std::size_t n = 0; n < tabs_.size(); ++n) {
        const bool shown = n == static_cast<std::size_t>(page);
        tabs_[n].setToggleState(shown, juce::dontSendNotification);
        for (juce::Component* const each : on_[n]) {
            each->setVisible(shown);
        }
    }
    refresh();
    repaint();
    if (on_page) {
        on_page();
    }
}

void NoteTabs::refresh()
{
    if (page_ == Page::scale) {
        const std::optional<engine::Scale>& scale = model_.view().scale;
        root_.follow(scale ? scale->root + 1 : 1);
        root_.setEnabled(scale.has_value());
        const auto named = engine::named_scales();
        const auto found = scale ? std::ranges::find(named, scale->steps, &engine::NamedScale::steps)
                                 : named.end();
        if (scale && found == named.end()) {
            scale_.show_text("Own choice");
        } else {
            scale_.follow(scale ? static_cast<int>(found - named.begin()) + 2 : 1);
        }
        for (int semitone = 0; semitone < engine::Scale::pitches; ++semitone) {
            pitches_[static_cast<std::size_t>(semitone)].setToggleState(
                scale && scale->has(semitone), juce::dontSendNotification);
        }
        for (juce::Component* const each : {&fit_, &step_up_, &step_down_}) {
            each->setEnabled(scale.has_value());
        }
        for_new_.setToggleState(scale == model_.project_scale(), juce::dontSendNotification);
    } else if (page_ == Page::groove) {
        const std::optional<engine::GrooveUse>& use = model_.groove();
        groove_.show_text(use ? juce::String::fromUTF8(model_.groove_name().c_str()) : "None");
        const engine::GrooveUse shown = use.value_or(engine::GrooveUse{});
        for (const auto& [cell, value] : {std::pair{&timing_, shown.timing},
                                          {&groove_velocity_, shown.velocity},
                                          {&first_, shown.quantize},
                                          {&random_, shown.random}}) {
            cell->setEnabled(use.has_value());
            cell->follow(value);
        }
        if (write_.isEnabled() != use.has_value()) {
            repaint(); // what is said about the outlines comes and goes
        }
        write_.setEnabled(use.has_value());
        show_amount();
        take_.setEnabled(model_.view().note_count > 0);
    } else if (page_ == Page::tools) {
        const Model::Quantize& how = model_.quantizing();
        const auto grids = Model::quantize_grids();
        to_.follow(static_cast<int>(std::ranges::find(grids, how.to) - grids.begin()) + 1);
        moves_.follow(how.starts && how.ends ? 3 : how.ends ? 2 : 1);
        strength_.follow(how.strength);
        swing_.follow(how.swing);
        near_.setToggleState(how.leave > 0, juce::dontSendNotification);
        starts_.follow(model_.humanizing().milliseconds);
        velocities_.follow(model_.humanizing().velocities);
        const Model::Odds odds = model_.odds();
        for (const auto& [cell, value] : {std::pair{&chance_, &odds.chance},
                                          {&repeats_, &odds.repeats},
                                          {&spread_, &odds.velocity_spread}}) {
            cell->setEnabled(model_.view().note_count > 0);
            if (*value) {
                cell->follow(**value);
            }
        }
        name_button(switch_off_, model_.all_off() ? "Switch on" : "Switch off");
        name_button(group_, odds.grouped ? "Ungroup" : "Group");
    } else if (page_ == Page::make) {
        for (const auto& follow : follow_) {
            follow();
        }
    }
}

juce::Rectangle<int> NoteTabs::message_area() const
{
    return getLocalBounds()
        .withHeight(tabs_height)
        .withTrimmedLeft(tabs_.back().getRight() + 8);
}

void NoteTabs::resized()
{
    auto area = getLocalBounds();
    auto row = area.removeFromTop(tabs_height);
    for (juce::TextButton& tab : tabs_) {
        tab.setBounds(row.removeFromLeft(tab_width));
    }
    const int width = (area.getWidth() - (columns - 1) * column_gap) / columns;
    std::array<juce::Rectangle<int>, columns> in;
    for (auto& column : in) {
        column = area.removeFromLeft(width);
        area.removeFromLeft(column_gap);
    }
    const auto put = [](juce::Rectangle<int>& column, juce::Component& control, int height) {
        control.setBounds(column.removeFromTop(height).reduced(0, 1));
    };
    const auto put_pair = [](juce::Rectangle<int>& column, juce::Component& first,
                             juce::Component& second) {
        auto both = column.removeFromTop(row_height).reduced(0, 1);
        first.setBounds(both.removeFromLeft((both.getWidth() - 4) / 2));
        second.setBounds(both.withTrimmedLeft(4));
    };

    // Scale: the pitches lie as the keys of a keyboard do, over two columns.
    auto [one, two, three] = in;
    one.removeFromTop(heading_height);
    put(one, root_row_, row_height + 2);
    put(one, scale_row_, row_height + 2);
    one.removeFromTop(6);
    put(one, fit_, row_height);
    put(one, for_new_, row_height);
    auto keys = two.getUnion(three).withTrimmedTop(heading_height).withHeight(2 * (row_height + 4));
    const double key = keys.getWidth() / 7.0;
    constexpr int places[] = {0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 11, 12}; // in half keys
    for (std::size_t n = 0; n < pitches_.size(); ++n) {
        const bool black = NoteEditorModel::black_key(static_cast<int>(n));
        const int x = juce::roundToInt(places[n] * key / 2.0);
        pitches_[n].setBounds(juce::Rectangle<int>(keys.getX() + x,
                                                   keys.getY() + (black ? 0 : keys.getHeight() / 2),
                                                   juce::roundToInt(key), keys.getHeight() / 2)
                                  .reduced(1));
    }
    for (auto* const column : {&two, &three}) {
        column->removeFromTop(heading_height + keys.getHeight() + heading_height);
    }
    put(two, octave_up_, row_height);
    put(two, octave_down_, row_height);
    put(three, step_up_, row_height);
    put(three, step_down_, row_height);

    // Groove.
    std::tie(one, two, three) = std::tie(in[0], in[1], in[2]);
    {
        auto beside = one.removeFromTop(row_height).reduced(0, 1); // its heading is at the left
        groove_.setBounds(beside.withTrimmedLeft(groove_name_width));
    }
    two.removeFromTop(heading_height);
    put(one, timing_, cell_height);
    put(one, groove_velocity_, cell_height);
    put(one, first_, cell_height);
    put(one, random_, cell_height);
    put(one, write_, row_height);
    put(two, amount_, cell_height);
    two.removeFromTop(6 + heading_height);
    amount_now_.setBounds(amount_.getLocalBounds().withTrimmedTop(18).removeFromRight(amount_now_width));
    put(two, take_, row_height);
    put(two, remove_, row_height);

    // Tools.
    std::tie(one, two, three) = std::tie(in[0], in[1], in[2]);
    for (auto* const column : {&one, &two, &three}) {
        column->removeFromTop(heading_height);
    }
    put(one, to_row_, row_height);
    put(one, moves_row_, row_height);
    put(one, strength_, cell_height);
    put(one, swing_, cell_height);
    put(one, near_, row_height - 4);
    put(one, quantize_, row_height);
    put(two, starts_, cell_height);
    put(two, velocities_, cell_height);
    put(two, humanize_, row_height);
    two.removeFromTop(6);
    put(two, chance_, cell_height);
    put(two, repeats_, cell_height);
    put_pair(three, split_, join_);
    put_pair(three, legato_, lengths_);
    put_pair(three, reverse_, turn_over_);
    put_pair(three, twice_, half_);
    put_pair(three, switch_off_, group_);
    put(three, spread_, cell_height);

    // Make: the step stands beside each name.
    for (std::size_t n = 0; n < makers_.size(); ++n) {
        auto column = in[n];
        Maker& maker = makers_[n];
        maker.step.setBounds(column.removeFromTop(row_height).removeFromRight(82).reduced(0, 1));
        for (const auto& cell : maker.cells) {
            put(column, *cell, cell_height);
        }
        if (n == 2) {
            column.removeFromTop(cell_height - row_height + 14);
            put(column, maker.chords, row_height);
            column.removeFromTop(cell_height - 14);
        }
        put(column, maker.make, row_height);
    }
}

void NoteTabs::paint(juce::Graphics& g)
{
    const auto heading = [&](const juce::String& text, const juce::Component& first, int y) {
        g.drawText(text, first.getX(), y, first.getWidth(), heading_height,
                   juce::Justification::centredLeft, true);
    };
    g.setColour(parts::to_juce(look::ink));
    g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    const int top = tabs_height;
    if (page_ == Page::scale) {
        heading("Scale", root_row_, top);
        g.drawText("Pitches", octave_up_.getX(), top, octave_up_.getWidth(), heading_height,
                   juce::Justification::centredLeft, true);
        heading("Move notes", octave_up_, octave_up_.getY() - heading_height);
    } else if (page_ == Page::groove) {
        g.drawText("Groove", timing_.getX(), groove_.getY(), groove_name_width, groove_.getHeight(),
                   juce::Justification::centredLeft, true);
        heading("The whole Project", amount_, top);
        heading("Your own", take_, take_.getY() - heading_height);
        if (model_.groove()) {
            g.setFont(parts::font(look::usual_text));
            g.setColour(parts::to_juce(look::muted));
            g.drawFittedText("Outlines show where the notes are heard.",
                             remove_.getBounds().translated(0, 34).withHeight(40),
                             juce::Justification::topLeft, 2);
        }
    } else if (page_ == Page::tools) {
        heading("Quantize", to_row_, top);
        heading("Humanize", starts_, top);
        heading("Change", split_, top);
    } else if (page_ == Page::make) {
        for (const Maker& maker : makers_) {
            g.drawText(maker.name, maker.make.getX(), maker.step.getY(), 70,
                       maker.step.getHeight(), juce::Justification::centredLeft, true);
        }
        g.setFont(parts::font(look::usual_text));
        g.setColour(parts::to_juce(look::muted));
        const auto on = makers_.back().chords.getBounds();
        g.drawText("On steps", on.translated(0, -16).withHeight(16),
                   juce::Justification::centredLeft, true);
    }
}

} // namespace evenflow::app
