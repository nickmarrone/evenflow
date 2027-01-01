// SPDX-License-Identifier: AGPL-3.0-or-later

#include "modulation_view.hpp"

#include "keyboard_focus.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include "preset_menu.hpp"
#include "track_text.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <variant>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 10;
constexpr int margin = 8;
constexpr int widest_left = 660;
constexpr int head_height = 34;
constexpr int cell_pitch = 34;
constexpr int column_gap = 12;
constexpr int picture_height = 34;
constexpr int steps_height = 58;
constexpr int shape_width = 150;
constexpr int least_shape_width = 96;
constexpr int least_right = 580; // shows every part of a mapping
constexpr int row_pitch = 36;
constexpr int titles_height = 18;
constexpr int message_height = 22;
constexpr int scroll_bar_width = 8;

template <class Views>
auto selected_in(const Views& views, const ModulationModel::View& view)
{
    const auto found = std::ranges::find_if(views, [&view](const auto& each) {
        return view.selected == engine::ModulationSource{each.id};
    });
    return found == views.end() ? nullptr : &*found;
}

std::string id_text(auto id)
{
    return std::to_string(static_cast<std::uint64_t>(id));
}

const char* about_voice(engine::VoiceOutput output)
{
    switch (output) {
    case engine::VoiceOutput::pitch:
        return "The pitch the voice plays, from five octaves below the reference note to five "
               "above.";
    case engine::VoiceOutput::gate: return "Up while the voice plays a note.";
    case engine::VoiceOutput::velocity: break;
    }
    return "The velocity of the voice's last note.";
}

} // namespace

// ---- What a note has of its own -------------------------------------------------------

class ModulationView::NoteChoice final : public juce::Button {
public:
    explicit NoteChoice(engine::NoteValue shown) : juce::Button({}), value(shown)
    {
        const auto [name, about] = [shown]() -> std::pair<const char*, const char*> {
            switch (shown) {
            case engine::NoteValue::velocity: return {"Velocity", "How hard the note was played"};
            case engine::NoteValue::pitch:
                return {"Pitch",
                        "Which note it is, from five octaves below note 60 to five above"};
            case engine::NoteValue::gate: return {"Gate", "On while the note is held"};
            case engine::NoteValue::bend:
                return {"Bend", "How far this note alone is bent, an octave a volt"};
            case engine::NoteValue::pressure:
                return {"Pressure", "How hard its key is pressed, from an MPE controller or its "
                                    "curves"};
            case engine::NoteValue::slide:
                return {"Slide", "How far the finger is along its key, half-way at rest"};
            case engine::NoteValue::release:
                return {"Release", "How fast its key came up, from then on"};
            case engine::NoteValue::random: break;
            }
            return {"Random", "A new value for each note, drawn when it starts"};
        }();
        name_ = name;
        about_ = about;
        setTitle("Note " + name_.toLowerCase());
        setToggleable(true);
        keep_focus_away(*this);
    }
    const engine::NoteValue value;

private:
    void paintButton(juce::Graphics& g, bool over, bool) override
    {
        auto area = getLocalBounds().toFloat();
        if (getToggleState() || over) {
            g.setColour(parts::to_juce(getToggleState() ? look::ink : look::edge));
            g.drawRoundedRectangle(area.reduced(1.0F), 3.0F, getToggleState() ? 2.0F : 1.0F);
        }
        area = area.reduced(6.0F, 4.0F);
        TagChip::paint(g, area.removeFromLeft(32.0F), look::Source::note,
                       "N" + juce::String(static_cast<int>(value) + 1));
        area.removeFromLeft(12.0F);
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        g.drawText(name_, area.removeFromLeft(74.0F), juce::Justification::centredLeft, false);
        g.setColour(parts::to_juce(look::muted));
        g.setFont(parts::font());
        g.drawText(about_, area, juce::Justification::centredLeft, true);
    }

    juce::String name_;
    juce::String about_;
};

// ---- One mapping ----------------------------------------------------------------------

ModulationView::AmountRow::AmountRow(const ModulationModel::AmountView& amount)
    : id(amount.id), curve(ModulationModel::curve_control())
{
    const bool is_offset = amount.mode == engine::ModulationMode::offset;
    const auto end = [](const ControlSpec& control, const char* tooltip) {
        auto made = std::make_unique<ValueSlider>(control);
        made->setSliderStyle(juce::Slider::LinearBar);
        made->setTooltip(tooltip);
        return made;
    };
    if (is_offset) {
        strength = std::make_unique<ValueSlider>(ModulationModel::strength_control());
        strength->setSliderStyle(juce::Slider::LinearHorizontal);
        strength->setTextBoxStyle(juce::Slider::TextBoxRight, false, 52, 24);
        strength->setTooltip("Strength: how far the CV moves it (double-click to reset)");
        strength->set_tells_now(true);
        moved.map.setTooltip("Modulates this strength with the CV that waits");
        plus.setTooltip("Modulates this strength with other CV");
    } else if (amount.mode == engine::ModulationMode::range) {
        minimum = end(amount.minimum_control, "Minimum: the value at the CV's lowest");
        maximum = end(amount.maximum_control, "Maximum: the value at the CV's highest; below "
                                              "the minimum, it works upside down");
    }
    offset.setTooltip("Adds to what the control says");
    range.setTooltip("Sets the value between two ends, in place of the control");
    offset.setToggleState(is_offset, juce::dontSendNotification);
    range.setToggleState(amount.mode == engine::ModulationMode::range, juce::dontSendNotification);
    octaves.setTooltip("Each volt moves it by exactly one octave");
    octaves.setToggleState(amount.mode == engine::ModulationMode::octaves,
                           juce::dontSendNotification);
    offset.setConnectedEdges(juce::Button::ConnectedOnRight);
    range.setConnectedEdges(amount.pitched
                                ? juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight
                                : juce::Button::ConnectedOnLeft);
    octaves.setConnectedEdges(juce::Button::ConnectedOnLeft);
    says_octaves.setFont(parts::font(look::smallest_text));
    destination.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    destination.setMinimumHorizontalScale(0.8F);
    curve.setSliderStyle(juce::Slider::LinearHorizontal);
    curve.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    polarity.setTooltip("Bipolar moves it both ways from where the control is, unipolar one way");
    remove.setTooltip("Removes this mapping");
    voices.setFont(parts::font(look::smallest_text));
    voices.setTooltip("Per voice: each note moves its own. Mono: what it moves has one value for "
                      "all, that of the most recent note, through its release");
    lateness.setFont(parts::font(look::smallest_text));
    lateness.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
    lateness.setTooltip("What it follows comes later than what it moves, so it is this late");
    for (juce::Label* const label : {&destination, &voices, &lateness, &says_octaves}) {
        label->setBorderSize({});
    }
    for (juce::Button* const button :
         std::initializer_list<juce::Button*>{&offset, &range, &octaves, &polarity, &plus}) {
        keep_focus_away(*button);
    }
    for (ValueSlider* const slider : {strength.get(), minimum.get(), maximum.get(), &curve}) {
        if (slider != nullptr) {
            slider->setScrollWheelEnabled(false); // it scrolls the list
        }
    }
}

// ---- The tab --------------------------------------------------------------------------

ModulationView::ModulationView(ModulationModel& model, PresetsModel& presets,
                               ClipCurvesModel& curves)
    : model_(model), presets_(presets), clip_curve_(curves, {}, engine::ModulatorId{})
{
    clip_curve_.on_message = [this](std::string message) { done(std::move(message)); };
    setWantsKeyboardFocus(true); // for the keys of Copy, Duplicate and Delete
    make_head();
    make_steps();
    make_press_button();
    reseed_.setTooltip("Gives it a new random sequence, with the settings as they are; undo "
                       "brings the old one back");
    reseed_.onClick = [this] {
        edit_modulator([&](const auto& shown) { return model_.reseed(shown.target, shown.id); });
    };
    set_default_.setTooltip("Makes the value it has now the one a double-click resets it to");
    set_default_.onClick = [this] {
        if (const auto* const macro = selected_macro()) {
            done(model_.set_macro_default(macro->id));
        }
    };
    waveforms_.on_pick = [this](engine::LfoWaveform waveform) {
        edit_modulator([&](const auto& shown) {
            return model_.set_setting(shown.id, engine::LfoSetting::waveform,
                                      static_cast<double>(waveform));
        });
    };
    for (const engine::NoteValue value :
         {engine::NoteValue::velocity, engine::NoteValue::pitch, engine::NoteValue::random,
          engine::NoteValue::bend, engine::NoteValue::pressure, engine::NoteValue::slide,
          engine::NoteValue::release}) {
        NoteChoice& note = *notes_.emplace_back(std::make_unique<NoteChoice>(value));
        note.onClick = [this, value] {
            if (view_.track && view_.track->track) {
                model_.select(engine::NoteValueSource{.track = *view_.track->track, .value = value});
                triggerAsyncUpdate();
            }
        };
        settings_.addChildComponent(note);
    }
    about_.setTitle("About this module");
    about_.setJustificationType(juce::Justification::topLeft);
    about_.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    settings_.addChildComponent(about_);
    for (juce::TextButton* const button : {&press_, &reseed_, &set_default_}) {
        keep_focus_away(*button);
        settings_.addChildComponent(*button);
    }
    for (juce::Component* const picture : std::initializer_list<juce::Component*>{
             &trace_, &envelope_, &waveforms_, &step_display_, &shift_left_, &shift_right_,
             &step_value_, &step_count_, &clip_curve_}) {
        settings_.addChildComponent(picture);
    }

    moves_.setTitle("Mappings title");
    moves_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    addAndMakeVisible(moves_);
    touched_.setTitle("Touched parameter");
    touched_.onClick = [this] {
        if (!view_.touched || !view_.selected) {
            return;
        }
        if (!view_.mapping) {
            model_.start_mapping(*view_.selected);
        }
        const auto [device, parameter] = view_.touched->destination;
        done(model_.click_plugin_parameter(device, parameter));
    };
    addAndMakeVisible(touched_);
    map_.setTooltip("Then click what it is to move: a volume, pan, mute or Send of a strip, a "
                    "setting of a Device or of another CV module, a plugin's parameter, or the "
                    "strength of a mapping");
    map_.onClick = [this] {
        if (view_.mapping == view_.selected) {
            model_.cancel_mapping();
        } else if (view_.selected) {
            model_.start_mapping(*view_.selected);
        }
        triggerAsyncUpdate();
    };
    addAndMakeVisible(map_);
    for (juce::TextButton* const button : {&touched_, &map_}) {
        keep_focus_away(*button);
    }
    for (auto [view, list] : {std::pair{&settings_view_, &settings_},
                              std::pair{&amounts_view_, &amounts_list_}}) {
        view->setViewedComponent(list, false);
        view->setScrollBarsShown(true, false);
        view->setScrollBarThickness(scroll_bar_width);
        addAndMakeVisible(view);
    }
    add_.setTooltip("Adds a CV module to the selected track or to the Project");
    add_.onClick = [this] { show_add_menu(); };
    keep_focus_away(add_);
    refresh();
    startTimerHz(refreshes_per_second);
    set_refresh_ms(*this, 1000 / refreshes_per_second);
}

ModulationView::~ModulationView()
{
    stopTimer();
    cancelPendingUpdate();
}

void ModulationView::make_head()
{
    addChildComponent(tag_);
    on_.setTooltip("Switches it off, with all it moves, or on");
    on_.onClick = [this] {
        edit_modulator([&](const auto& shown) {
            return model_.set_modulator_on(shown.target, shown.id, !shown.modulator.on);
        });
    };
    name_.setEditable(true, false, false);
    name_.setColour(juce::Label::outlineColourId, parts::to_juce(look::edge));
    name_.setColour(juce::Label::backgroundColourId, parts::to_juce(look::well));
    name_.onTextChange = [this] {
        const std::string name = name_.getText().toStdString();
        if (const auto* const macro = selected_macro()) {
            done(model_.rename_macro(macro->id, name));
            return;
        }
        edit_modulator([&](const auto& shown) {
            return model_.rename_modulator(shown.target, shown.id, name);
        });
    };
    colour_.setTooltip("Its colour");
    colour_.onClick = [this] { show_colour_menu(); };
    duplicate_.setTooltip("Adds a copy after it, with its mappings or without");
    duplicate_.onClick = [this] { show_duplicate_menu(); };
    move_.setTooltip("Moves it, with its mappings, to the Project, Main or another track");
    move_.onClick = [this] { show_move_menu(); };
    presets_button_.setTooltip("Loads a preset, and saves the settings as one or as the default");
    presets_button_.onClick = [this] {
        if (const auto* const shown = selected_modulator()) {
            show_presets(presets_button_, *this, presets_, presets_.of(shown->id),
                         [this](const std::string& message) { done(message); });
        }
    };
    per_voice_.setTooltip("A copy for each note, which starts with it, rather than one for all");
    per_voice_.onClick = [this] {
        edit_modulator([&](const auto& shown) {
            return model_.set_per_voice(shown.target, shown.id, !view_.per_voice);
        });
    };
    remove_.setTooltip("Removes it, with its mappings");
    remove_.onClick = [this] {
        if (const auto* const macro = selected_macro()) {
            done(model_.remove_macro(macro->id));
            return;
        }
        edit_modulator([&](const auto& shown) {
            return model_.remove_modulator(shown.target, shown.id);
        });
    };
    addChildComponent(name_);
    for (juce::Button* const button :
         std::initializer_list<juce::Button*>{&on_, &colour_, &duplicate_, &move_, &presets_button_,
                                              &per_voice_, &remove_}) {
        keep_focus_away(*button);
        addChildComponent(*button);
    }
}

void ModulationView::make_steps()
{
    step_display_.on_pick = [this](int step) {
        if (const auto* const sequencer = selected_sequencer()) {
            picked_steps_[sequencer->id] = step;
            show_pictures();
        }
    };
    step_display_.on_draw = [this](int step, double value, Gesture gesture) {
        edit_sequencer([&](const auto& sequencer) {
            return model_.set_step(sequencer.target, sequencer.id, step, value, gesture);
        });
    };
    step_value_.slider().setTitle("Step value");
    step_value_.slider().setTooltip(
        "The value of the step picked on the display (double-click to reset)");
    step_value_.on_change = [this] {
        edit_sequencer([&](const auto& sequencer) {
            return model_.set_step(sequencer.target, sequencer.id, picked_steps_[sequencer.id],
                                   step_value_.slider().getValue(), step_value_.slider().gesture());
        });
    };
    step_count_.slider().setTitle("Step count");
    step_count_.slider().setTooltip(
        "How many steps it plays; those a shorter list leaves out come back with a longer one "
        "until the Project is closed (double-click to reset)");
    step_count_.on_change = [this] {
        edit_sequencer([&](const auto& sequencer) {
            return model_.set_step_count(
                sequencer.target, sequencer.id,
                static_cast<int>(std::lround(step_count_.slider().getValue())));
        });
    };
    const auto shift = [this](juce::TextButton& button, int by, const char* title,
                              const char* tooltip) {
        button.setTitle(title);
        button.setTooltip(tooltip);
        button.onClick = [this, by] {
            edit_sequencer([&](const auto& sequencer) {
                return model_.shift_steps(sequencer.target, sequencer.id, by);
            });
        };
        keep_focus_away(button);
    };
    shift(shift_left_, -1, "Shift steps left",
          "Moves every step one place earlier, the first coming round to the end");
    shift(shift_right_, 1, "Shift steps right",
          "Moves every step one place later, the last coming round to the start");
}

void ModulationView::make_press_button()
{
    // Held while the mouse holds it; a click from the keyboard or a screen reader is a press
    // let go at once. An LFO only starts its cycle again.
    const auto is_lfo = [](const ModulationModel::ModuleView& shown) {
        return shown.modulator.lfo() != nullptr;
    };
    press_.onStateChange = [this, is_lfo] {
        const bool down = press_.isDown();
        if (down && !pressed_) {
            const auto* const shown = selected_modulator();
            if (shown && !is_lfo(*shown)) {
                pressed_ = std::pair{shown->target, shown->id};
                done(model_.press(shown->target, shown->id, true));
            }
        } else if (!down && pressed_) {
            const auto [target, id] = *pressed_;
            pressed_.reset();
            let_go_ = true;
            done(model_.press(target, id, false));
        }
    };
    press_.onClick = [this, is_lfo] {
        if (std::exchange(let_go_, false)) {
            return;
        }
        edit_modulator([&](const auto& shown) {
            if (is_lfo(shown)) {
                return model_.retrigger_lfo(shown.target, shown.id);
            }
            std::string said = model_.press(shown.target, shown.id, true);
            return said.empty() ? model_.press(shown.target, shown.id, false) : said;
        });
    };
}

void ModulationView::timerCallback()
{
    refresh();
}

void ModulationView::handleAsyncUpdate()
{
    refresh();
}

void ModulationView::done(std::string message)
{
    if (message != message_) {
        message_ = std::move(message);
        resized(); // it takes room
        repaint();
    }
    // The rows follow once the click that made the edit is over: an edit can remove the row
    // the click was on.
    triggerAsyncUpdate();
}

void ModulationView::refresh()
{
    ModulationModel::View view = model_.view();
    if ((view.project != view_.project || view.selected != view_.selected) && !message_.empty()) {
        message_.clear(); // what was said was about another Source
        resized();
        repaint();
    }
    view_ = std::move(view);
    items_ = source_settings(model_, view_);

    std::string structure = std::to_string(view_.project.project);
    if (view_.selected) {
        structure += "," + std::to_string(view_.selected->index());
    }
    if (const auto* const shown = selected_modulator()) {
        structure += "," + id_text(shown->id);
    } else if (const auto* const macro = selected_macro()) {
        structure += "," + id_text(macro->id);
    }
    for (const SourceSetting& item : items_) {
        const ControlSpec& control = item.setting.control;
        structure += "|" + item.setting.name + std::to_string(static_cast<int>(item.what)) + ":"
                     + std::to_string(static_cast<int>(item.setting.type)) + ":"
                     + std::to_string(control.max) + ":" + std::to_string(control.default_value);
        for (const std::string& choice : item.setting.choices) {
            structure += ";" + choice;
        }
    }
    if (structure != settings_structure_) {
        settings_structure_ = std::move(structure);
        rebuild_settings();
    }
    structure = view_.selected_name;
    for (const auto& amount : view_.amounts) {
        structure += "," + id_text(amount.id);
        if (amount.mode == engine::ModulationMode::range) {
            // Another CV output can have another span.
            structure += "r" + std::to_string(amount.maximum_control.max);
        }
        structure += amount.mode == engine::ModulationMode::octaves ? "o" : amount.pitched ? "p" : "";
    }
    if (structure != amounts_structure_) {
        amounts_structure_ = std::move(structure);
        rebuild_amounts();
    }
    show_head();
    show_settings();
    show_pictures();
    show_amounts();
    show_touched();
}

void ModulationView::rebuild_settings()
{
    cells_.clear();
    for (std::size_t n = 0; n < items_.size(); ++n) {
        if (items_[n].what != SourceSetting::What::cell) {
            cells_.push_back(nullptr);
            continue;
        }
        const SourceSetting& item = items_[n];
        SettingCell& cell = *cells_.emplace_back(
            std::make_unique<SettingCell>(item.setting, utf8(item.shown_name)));
        cell.set_tip(utf8(item.tip));
        // By the place, as the settings are made anew with every refresh.
        cell.on_set = [this, n](double value, Gesture gesture) {
            if (n < items_.size() && items_[n].set) {
                const auto set = items_[n].set;
                done(set(value, gesture));
            }
        };
        cell.on_map = [this, n] {
            if (n < items_.size() && items_[n].map) {
                const auto map = items_[n].map;
                done(map());
            }
        };
        settings_.addAndMakeVisible(cell);
    }
    settings_view_.setViewPosition(0, 0);
    resized();
    repaint();
}

void ModulationView::rebuild_amounts()
{
    amounts_.clear();
    for (const auto& amount : view_.amounts) {
        AmountRow& row = *amounts_.emplace_back(std::make_unique<AmountRow>(amount));
        const engine::AmountId id = amount.id;
        const auto slide = [this](ValueSlider& slider, auto&& set) {
            slider.onValueChange = [this, &slider, set] { done(set(slider)); };
            amounts_list_.addAndMakeVisible(slider);
        };
        if (row.strength) {
            slide(*row.strength, [this, id](ValueSlider& slider) {
                return model_.set_strength(
                    id, ModulationModel::strength_from_control(slider.getValue()), slider.gesture());
            });
            row.moved.map.onClick = [this, id] { done(model_.click_amount(id)); };
            row.plus.onClick = [this, id, &plus = row.plus] { show_strength_menu(id, plus); };
            amounts_list_.addChildComponent(row.moved.tag);
            amounts_list_.addAndMakeVisible(row.plus);
            amounts_list_.addChildComponent(row.moved.map);
        } else if (row.minimum) {
            slide(*row.minimum, [this, id](ValueSlider& slider) {
                return model_.set_minimum(id, slider.getValue(), slider.gesture());
            });
            slide(*row.maximum, [this, id](ValueSlider& slider) {
                return model_.set_maximum(id, slider.getValue(), slider.gesture());
            });
        }
        slide(row.curve, [this, id](ValueSlider& slider) {
            return model_.set_curve(id, ModulationModel::curve_from_control(slider.getValue()),
                                    slider.gesture());
        });
        row.polarity.onClick = [this, id, &button = row.polarity] {
            done(model_.set_unipolar(id, button.getButtonText() == "Bipolar"));
        };
        row.offset.onClick = [this, id] {
            done(model_.set_mode(id, engine::ModulationMode::offset));
        };
        row.range.onClick = [this, id] { done(model_.set_mode(id, engine::ModulationMode::range)); };
        row.octaves.onClick = [this, id] {
            done(model_.set_mode(id, engine::ModulationMode::octaves));
        };
        row.remove.onClick = [this, id] { done(model_.remove_amount(id)); };
        if (amount.pitched) {
            amounts_list_.addAndMakeVisible(row.octaves);
        }
        if (amount.mode == engine::ModulationMode::octaves) {
            row.curve.setVisible(false); // a volt is an octave, whatever else
            amounts_list_.addAndMakeVisible(row.says_octaves);
        }
        for (juce::Component* const part : std::initializer_list<juce::Component*>{
                 &row.destination, &row.offset, &row.range, &row.voices, &row.lateness,
                 &row.remove}) {
            amounts_list_.addAndMakeVisible(part);
        }
        if (amount.mode == engine::ModulationMode::offset && !amount.source_unipolar) {
            amounts_list_.addAndMakeVisible(row.polarity);
        }
    }
    layout_amounts();
    repaint();
}

// ---- What is selected -------------------------------------------------------------------

const ModulationModel::ModuleView* ModulationView::selected_modulator() const
{
    const ModulationModel::ModuleView* const shown = view_.selected_module();
    return shown != nullptr && ModulationModel::has_own_view(shown->modulator.kind) ? shown
                                                                                   : nullptr;
}

const ModulationModel::ModuleView* ModulationView::selected_sequencer() const
{
    const ModulationModel::ModuleView* const shown = selected_modulator();
    return shown != nullptr && shown->modulator.step_sequencer() != nullptr ? shown : nullptr;
}

const ModulationModel::MacroView* ModulationView::selected_macro() const
{
    return selected_in(view_.macros, view_);
}

std::string ModulationView::owner_name() const
{
    if (const auto* const shown = selected_modulator()) {
        const auto owner =
            std::ranges::find(view_.owners, shown->target, &ModulationModel::OwnerView::target);
        return owner == view_.owners.end() ? std::string() : owner->name;
    }
    return view_.track_name;
}

template <class Edit>
void ModulationView::edit_modulator(Edit&& edit)
{
    if (const auto* const shown = selected_modulator()) {
        done(std::forward<Edit>(edit)(*shown));
    }
}

template <class Edit>
void ModulationView::edit_sequencer(Edit&& edit)
{
    if (const auto* const sequencer = selected_sequencer()) {
        done(std::forward<Edit>(edit)(*sequencer));
    }
}

std::optional<engine::ModulatorId> ModulationView::modulator_shown() const
{
    const auto* const shown = selected_modulator();
    return shown ? std::optional(shown->id) : std::nullopt;
}

void ModulationView::duplicate_shown()
{
    edit_modulator([&](const auto& shown) {
        return model_.duplicate_modulator(shown.target, shown.id, false);
    });
}

void ModulationView::remove_shown()
{
    edit_modulator([&](const auto& shown) {
        return model_.remove_modulator(shown.target, shown.id);
    });
}

// ---- Showing it -------------------------------------------------------------------------

void ModulationView::show_head()
{
    const auto* const shown = selected_modulator();
    const auto* const macro = selected_macro();
    const bool any = view_.selected.has_value();
    const auto kind = any ? model_.kind_of(*view_.selected) : look::Source::note;
    head_.show(any ? utf8(view_.selected_name) : juce::String("No CV module"),
               any ? utf8(owner_name()) : juce::String(),
               any ? std::optional(look::source_colour(kind)) : std::nullopt);
    const auto see = [](juce::Component& part, bool visible) {
        const bool changes = part.isVisible() != visible;
        part.setVisible(visible);
        return changes;
    };
    tag_.show(kind, any ? utf8(model_.tag_of(*view_.selected)) : juce::String());
    bool changed = see(tag_, any);
    changed = see(on_, shown != nullptr) || changed;
    changed = see(name_, shown || macro != nullptr) || changed;
    changed = see(colour_, shown || macro != nullptr) || changed;
    changed = see(remove_, shown || macro != nullptr) || changed;
    changed = see(duplicate_, shown != nullptr) || changed;
    changed = see(move_, shown != nullptr) || changed;
    changed = see(presets_button_, shown != nullptr) || changed;
    changed = see(per_voice_, view_.can_be_per_voice) || changed;
    std::optional<engine::Colour> colour;
    if (shown) {
        const juce::String word = engine::modulator_kind_name(shown->modulator.kind);
        name_.setTitle(word + " name");
        name_.setTooltip("Its name: click to change it");
        on_.setTitle("On");
        on_.setToggleState(shown->modulator.on, juce::dontSendNotification);
        colour_.setTitle("Colour");
        per_voice_.setToggleState(view_.per_voice, juce::dontSendNotification);
        colour = shown->modulator.colour;
        if (!name_.isBeingEdited()) {
            name_.setText(utf8(shown->modulator.name), juce::dontSendNotification);
        }
    } else if (macro != nullptr) {
        name_.setTitle("Macro name");
        name_.setTooltip("Its name: click to change it. Empty, it is that of its first mapping");
        colour_.setTitle("Macro colour");
        colour = macro->colour;
        if (!name_.isBeingEdited()) {
            name_.setText(utf8(macro->own_name.empty() ? macro->name : macro->own_name),
                          juce::dontSendNotification);
        }
    }
    // Its own name, or in grey the one a Macro goes by.
    name_.setColour(juce::Label::textColourId,
                    parts::to_juce(macro != nullptr && macro->own_name.empty() ? look::muted
                                                                               : look::ink));
    colour_.setColour(juce::TextButton::textColourOffId,
                      parts::to_juce(colour.value_or(look::ink)));
    remove_.setTitle("Remove " + utf8(view_.selected_name));
    if (changed) {
        resized();
    }
}

void ModulationView::show_settings()
{
    const bool waits = view_.mapping.has_value();
    for (std::size_t n = 0; n < items_.size() && n < cells_.size(); ++n) {
        const SourceSetting& item = items_[n];
        if (item.what == SourceSetting::What::press) {
            press_.setEnabled(item.enabled || pressed_.has_value());
            press_.setTooltip("Starts it again, whatever its trigger; an envelope is held until "
                              "this is let go. Not for one that is synced");
        }
        if (cells_[n]) {
            cells_[n]->show(item.setting, waits);
            cells_[n]->show_in_use(item.enabled);
        }
    }
    for (const auto& note : notes_) {
        const auto* const value =
            view_.selected ? std::get_if<engine::NoteValueSource>(&*view_.selected) : nullptr;
        note->setVisible(value != nullptr);
        note->setToggleState(value != nullptr && value->value == note->value,
                             juce::dontSendNotification);
    }
    juce::String about;
    if (!view_.selected) {
        about = "Choose a CV module in the left panel, or add one with + CV module.";
    } else if (const auto* const voice = std::get_if<engine::VoiceSource>(&*view_.selected)) {
        about = about_voice(voice->output);
    } else if (selected_macro() != nullptr) {
        about = "A Macro belongs to a Stack, and moves all that is mapped to it.";
    }
    about_.setVisible(about.isNotEmpty());
    about_.setText(about, juce::dontSendNotification);
}

void ModulationView::show_pictures()
{
    const auto* const shown = selected_modulator();
    if (!shown) {
        trace_.follow(std::nullopt, {});
        return;
    }
    const auto kind = model_.kind_of(engine::ModulationSource{shown->id});
    const auto colour = parts::to_juce(look::source_colour(kind));
    trace_.follow(shown->id, shown->modulator.on ? colour : parts::to_juce(look::muted));
    if (shown->modulator.of_clips()) {
        clip_curve_.set_source(shown->id);
        clip_curve_.refresh();
    }
    if (const engine::Lfo* const lfo = shown->modulator.lfo()) {
        waveforms_.show(lfo->waveform);
    }
    if (const engine::Envelope* const envelope = shown->modulator.envelope()) {
        envelope_.show(*envelope, shown->output);
    }
    if (const auto* const sequencer = selected_sequencer()) {
        const engine::StepSequencer& settings = *sequencer->modulator.step_sequencer();
        int& picked = picked_steps_[sequencer->id];
        picked = std::clamp(picked, 0, settings.count - 1);
        step_display_.show(settings, picked);
        step_value_.set_name("Step " + juce::String(picked + 1));
        step_value_.follow(std::round(settings.steps[static_cast<std::size_t>(picked)] * 100.0));
        step_count_.follow(settings.count);
    }
}

void ModulationView::show_amounts()
{
    const bool waits = view_.mapping.has_value();
    bool relaid = false;
    for (std::size_t n = 0; n < amounts_.size() && n < view_.amounts.size(); ++n) {
        const auto& amount = view_.amounts[n];
        AmountRow& row = *amounts_[n];
        // A track's name can be in any script.
        const juce::String destination = utf8(amount.destination);
        row.destination.setText(destination, juce::dontSendNotification);
        row.destination.setTitle("Destination " + juce::String(n + 1));
        row.destination.setTooltip(destination); // the row may be too narrow for it
        row.curve.setTitle(destination + " curve");
        row.curve.setTooltip("Curve " + row.curve.getTextFromValue(row.curve.getValue())
                             + ": above 0 the CV gets to its ends sooner, below 0 later "
                               "(double-click to make it straight)");
        row.polarity.setTitle(destination + " polarity");
        row.offset.setTitle(destination + " as an Offset");
        row.range.setTitle(destination + " as a Range");
        row.octaves.setTitle(destination + " by 1 V/oct");
        row.says_octaves.setTitle(destination + " moves");
        row.remove.setTitle("Remove " + destination);
        row.voices.setTitle(destination + " voices");
        row.voices.setText(juce::String(amount.voices), juce::dontSendNotification);
        row.lateness.setTitle(destination + " lateness");
        row.lateness.setText(juce::String(amount.lateness), juce::dontSendNotification);
        if (row.lateness.isVisible() == amount.lateness.empty()) {
            row.lateness.setVisible(!amount.lateness.empty());
            relaid = true;
        }
        if (row.voices.isVisible() == amount.voices.empty()) {
            row.voices.setVisible(!amount.voices.empty());
            relaid = true;
        }
        if (row.strength) {
            row.strength->setTitle(destination + " strength");
            row.moved.map.setTitle("Map " + destination + " strength");
            row.plus.setTitle("Move " + destination + " strength");
            // MOD-6: the mark, and the value moving.
            const ControlModulation moves = amount.modulation.in_units(
                [](double value) { return ModulationModel::control_from_strength(value); });
            row.strength->follow(
                moves.shown(ModulationModel::control_from_strength(amount.strength)));
            relaid = row.moved.show(
                         *row.strength, moves,
                         [&row](double value) { return row.strength->getTextFromValue(value); },
                         waits)
                     || relaid;
            row.plus.setVisible(!waits);
        } else if (row.minimum) {
            row.minimum->setTitle(destination + " minimum");
            row.maximum->setTitle(destination + " maximum");
            row.minimum->follow(amount.minimum);
            row.maximum->follow(amount.maximum);
        }
        row.curve.follow(ModulationModel::control_from_curve(amount.curve));
        row.polarity.setButtonText(amount.unipolar ? "Unipolar" : "Bipolar");
    }
    if (relaid) {
        repaint();
        layout_amounts();
    }
    const auto count = static_cast<int>(view_.amounts.size());
    const bool waiting_here = waits && view_.mapping == view_.selected;
    juce::String said = !view_.selected ? juce::String()
                        : count == 0    ? juce::String("Moves nothing yet")
                                        : "Moves " + juce::String(count)
                                           + (count == 1 ? " setting" : " settings");
    if (waits) {
        said = waiting_here ? said + ". Click what it is to move; Esc cancels"
                            : "Click what " + utf8(view_.mapping_source) + " is to move; Esc cancels";
        if (view_.mapping_per_voice) {
            said += " (mono, but for what has a value for each note)";
        }
    }
    moves_.setText(said, juce::dontSendNotification);
    moves_.setTooltip(said);
    map_.setVisible(view_.selected.has_value());
    map_.setTitle("Map " + utf8(view_.selected_name));
    map_.setButtonText(waiting_here ? "Cancel" : "Map");
    map_.setToggleState(waiting_here, juce::dontSendNotification);
}

void ModulationView::show_touched()
{
    // Always there, so that the user learns that it can be done.
    const bool mappable = view_.touched && view_.selected && view_.touched->mappable;
    touched_.setVisible(view_.selected.has_value());
    touched_.setEnabled(mappable);
    const juce::String how = "Modulates the parameter last touched in a plugin's window";
    touched_.setTooltip(view_.touched ? how + ": " + utf8(view_.touched->name) : how);
    touched_.setDescription(view_.touched ? utf8(view_.touched->name) : juce::String());
}

// ---- Menus --------------------------------------------------------------------------------

void ModulationView::show_colour_menu()
{
    const auto* const shown = selected_modulator();
    const auto* const macro = selected_macro();
    if (!shown && macro == nullptr) {
        return;
    }
    const auto now = shown ? shown->modulator.colour : macro->colour;
    juce::Component::SafePointer<ModulationView> self(this);
    std::function<std::string(ModulationView&, std::optional<engine::Colour>)> set;
    if (shown) {
        set = [target = shown->target, id = shown->id](ModulationView& view, auto colour) {
            return view.model_.set_modulator_colour(target, id, colour);
        };
    } else {
        set = [id = macro->id](ModulationView& view, auto colour) {
            return view.model_.set_macro_colour(id, colour);
        };
    }
    const auto choose = [self, set](std::optional<engine::Colour> colour) {
        if (self != nullptr) {
            self->done(set(*self, colour));
        }
    };
    juce::PopupMenu menu;
    menu.addItem("Default", true, !now.has_value(), [choose] { choose(std::nullopt); });
    for (const NamedColour& named : colour_choices()) {
        juce::PopupMenu::Item item(juce::String(named.name));
        item.setColour(parts::to_juce(named.colour))
            .setTicked(now == named.colour)
            .setAction([choose, colour = named.colour] { choose(colour); });
        menu.addItem(item);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&colour_));
}

void ModulationView::show_duplicate_menu()
{
    const auto* const shown = selected_modulator();
    if (!shown) {
        return;
    }
    juce::Component::SafePointer<ModulationView> self(this);
    const auto duplicate = [self, target = shown->target, id = shown->id](bool with_amounts) {
        return [self, target, id, with_amounts] {
            if (self != nullptr) {
                self->done(self->model_.duplicate_modulator(target, id, with_amounts));
            }
        };
    };
    juce::PopupMenu menu;
    menu.addItem("With Its Mappings", duplicate(true));
    menu.addItem("Without Mappings", duplicate(false));
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&duplicate_));
}

void ModulationView::show_move_menu()
{
    const auto* const shown = selected_modulator();
    if (!shown) {
        return;
    }
    juce::Component::SafePointer<ModulationView> self(this);
    juce::PopupMenu menu;
    if (shown->modulator.of_clips()) {
        menu.addSectionHeader("Its curves are in this track's clips");
    }
    for (const auto& owner : view_.owners) {
        menu.addItem(utf8(owner.name),
                     owner.target != shown->target && !shown->modulator.of_clips(),
                     owner.target == shown->target,
                     [self, target = shown->target, id = shown->id, to = owner.target] {
                         if (self != nullptr) {
                             self->done(self->model_.move_modulator(target, id, to));
                         }
                     });
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&move_));
}

void ModulationView::show_strength_menu(engine::AmountId amount, juce::Component& at)
{
    juce::Component::SafePointer<ModulationView> self(this);
    juce::PopupMenu menu;
    menu.addSectionHeader("Move this strength with");
    for (const auto& group : model_.source_groups(view_)) {
        for (const auto& source : group.items) {
            juce::PopupMenu::Item item(utf8(source.tag) + "  " + utf8(source.name));
            item.setColour(parts::to_juce(look::source_colour(source.kind)))
                .setAction([self, amount, which = source.source] {
                    if (self != nullptr) {
                        self->done(self->model_.map_strength(which, amount));
                    }
                });
            menu.addItem(item);
        }
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&at));
}

void ModulationView::show_add_menu()
{
    juce::PopupMenu menu;
    const auto said = [this](const std::string& message) { done(message); };
    if (view_.track) {
        menu.addSectionHeader("On " + utf8(view_.track_name));
        add_modulator_items(menu, *this, model_, *view_.track, said);
    }
    menu.addSectionHeader("In the Project");
    juce::PopupMenu project;
    add_modulator_items(view_.track ? project : menu, *this, model_, view_.project, said);
    if (view_.track) {
        menu.addSubMenu("Project", project);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&add_));
}

void add_modulator_items(juce::PopupMenu& menu, juce::Component& owner, ModulationModel& model,
                         const ModulationModel::Target& target,
                         std::function<void(const std::string&)> done)
{
    const juce::Component::SafePointer<juce::Component> self(&owner);
    const auto add = [&](const char* name, const engine::ModulatorKind& kind, bool enabled) {
        menu.addItem(name, enabled, false, [self, &model, target, done, kind] {
            if (self != nullptr) {
                done(model.add_module(target, kind));
            }
        });
    };
    add("LFO", engine::Lfo{}, true);
    add("Envelope", engine::Envelope{}, true);
    add("Step sequencer", engine::StepSequencer{}, true);
    add("Follower", engine::Follower{}, true);
    add("Random", engine::RandomModulator{}, true);
    if (model.takes_clip_modulation(target)) {
        add("Clip Modulation", engine::ClipModulation{}, model.can_add_clip_modulation(target));
    }
}

// ---- Places -------------------------------------------------------------------------------

void ModulationView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    g.setColour(parts::to_juce(look::panel));
    g.fillRoundedRectangle(left_.toFloat(), 4.0F);
    g.fillRoundedRectangle(right_.toFloat(), 4.0F);
    g.setColour(parts::to_juce(look::line));
    if (tag_.isVisible()) {
        g.fillRect(left_.withHeight(1).translated(0, head_height));
    }
    if (!message_.empty()) {
        g.setColour(parts::to_juce(look::warning));
        g.setFont(parts::font());
        g.drawText(utf8(message_), getLocalBounds().removeFromBottom(message_height).reduced(margin, 0),
                   juce::Justification::centredLeft, true);
    }
    if (amounts_.empty()) {
        return;
    }
    const AmountRow& first = *amounts_.front();
    g.setColour(parts::to_juce(look::muted));
    g.setFont(parts::font(look::smallest_text));
    const auto over = [&](const juce::Component& column, const char* name, int width) {
        g.drawText(name, amounts_view_.getX() + column.getX(), amounts_view_.getY() - titles_height,
                   width, titles_height, juce::Justification::centredLeft, false);
    };
    if (first.strength || first.minimum) {
        over(first.strength ? *first.strength : *first.minimum, "Strength or range", 110);
    }
    over(first.curve, "Curve", 40);
    over(first.plus, "Map", 30);
    if (std::ranges::any_of(amounts_, [](const auto& row) { return row->voices.isVisible(); })) {
        over(first.voices, "Voices", 50);
    }
}

std::vector<PaintedPart> ModulationView::painted_parts() const
{
    if (message_.empty()) {
        return {};
    }
    return {{.role = "text",
             .name = "Message",
             .value = utf8(message_),
             .bounds = getLocalBounds().removeFromBottom(message_height).reduced(margin, 0)}};
}

int ModulationView::columns() const
{
    return items_.empty() ? 1 : std::max(items_.back().column + 1, 2);
}

void ModulationView::resized()
{
    auto area = getLocalBounds();
    if (!message_.empty()) {
        area.removeFromBottom(message_height);
    }
    area = area.reduced(margin, 6);
    left_ = area.removeFromLeft(std::min(widest_left, std::max(area.getWidth() * 45 / 100,
                                                         area.getWidth() - least_right)));
    area.removeFromLeft(6);
    right_ = area;

    auto head = left_.withHeight(head_height).reduced(8, 4);
    const auto place = [&head](juce::Component& part, int width) {
        if (part.isVisible()) {
            part.setBounds(head.removeFromLeft(width));
            head.removeFromLeft(4);
        }
    };
    if (remove_.isVisible()) {
        remove_.setBounds(head.removeFromRight(26));
        head.removeFromRight(4);
    }
    place(tag_, 32);
    place(on_, 26);
    // The name has what the others leave.
    int others = 0;
    const std::array buttons{std::pair{&colour_, 58}, std::pair{&duplicate_, 70},
                             std::pair{&move_, 62}, std::pair{&presets_button_, 62},
                             std::pair{&per_voice_, 70}};
    for (const auto& [button, width] : buttons) {
        others += button->isVisible() ? width + 4 : 0;
    }
    place(name_, std::clamp(head.getWidth() - others - 4, 60, 140));
    for (const auto& [button, width] : buttons) {
        place(*button, width);
    }
    settings_view_.setBounds(left_.withTrimmedTop(head_height + 1).reduced(0, 2));
    layout_settings();

    auto title = right_.withHeight(head_height).reduced(8, 4);
    map_.setBounds(title.removeFromRight(70));
    title.removeFromRight(6);
    touched_.setBounds(title.removeFromRight(130));
    title.removeFromRight(6);
    moves_.setBounds(title);
    amounts_view_.setBounds(
        right_.withTrimmedTop(head_height + titles_height).reduced(6, 0).withTrimmedBottom(4));
    layout_amounts();
}

void ModulationView::layout_settings()
{
    using What = SourceSetting::What;
    const auto see = [](juce::Component& part, bool visible) { part.setVisible(visible); };
    const auto* const shown = selected_modulator();
    const engine::Modulator* const modulator = shown != nullptr ? &shown->modulator : nullptr;
    const bool lfo = modulator != nullptr && modulator->lfo() != nullptr;
    const bool envelope = modulator != nullptr && modulator->envelope() != nullptr;
    const bool steps = modulator != nullptr && modulator->step_sequencer() != nullptr;
    const bool follower = modulator != nullptr && modulator->follower() != nullptr;
    see(waveforms_, lfo);
    see(envelope_, envelope);
    see(trace_, modulator != nullptr && !envelope && !steps);
    see(clip_curve_, modulator != nullptr && modulator->of_clips());
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &step_display_, &step_value_, &step_count_, &shift_left_, &shift_right_}) {
        see(*part, steps);
    }
    const auto has = [this](What what) {
        return std::ranges::find(items_, what, &SourceSetting::what) != items_.end();
    };
    see(press_, steps || has(What::press));
    see(reseed_, has(What::reseed));
    see(set_default_, selected_macro() != nullptr);

    settings_.setSize(std::max(0, settings_view_.getWidth() - scroll_bar_width), 10);
    auto area = settings_.getLocalBounds().withHeight(10'000).withTrimmedLeft(12).withTrimmedRight(4);
    area.removeFromTop(4);
    if (lfo) {
        auto row = area.removeFromTop(picture_height).withTrimmedBottom(6);
        waveforms_.setBounds(row.removeFromLeft(264));
        row.removeFromLeft(8);
        trace_.setBounds(row);
    } else if (steps) {
        step_display_.setBounds(area.removeFromTop(steps_height).withTrimmedBottom(4));
        auto row = area.removeFromTop(cell_pitch);
        const auto button = [&row](juce::Component& part, int width) {
            part.setBounds(row.removeFromLeft(width).withSizeKeepingCentre(width, 26));
            row.removeFromLeft(6);
        };
        button(shift_left_, 28);
        button(shift_right_, 28);
        press_.setBounds(row.removeFromRight(80).withSizeKeepingCentre(80, 26));
        row.removeFromRight(12);
        step_value_.setBounds(row.removeFromLeft((row.getWidth() - 12) / 2));
        row.removeFromLeft(12);
        step_count_.setBounds(row);
    } else if (envelope) {
        const int shape = std::clamp(area.getWidth() / 4 - 20, least_shape_width, shape_width);
        envelope_.setBounds(area.withHeight(5 * cell_pitch - 6).withWidth(shape));
        area.removeFromLeft(shape + column_gap);
    } else if (modulator != nullptr && !follower) {
        trace_.setBounds(area.removeFromTop(picture_height + 6).withTrimmedBottom(6));
    }

    const int count = columns();
    const int width = std::min(320, (area.getWidth() - (count - 1) * column_gap) / count);
    std::vector<int> down(static_cast<std::size_t>(count), 0);
    for (std::size_t n = 0; n < items_.size() && n < cells_.size(); ++n) {
        const auto column = static_cast<std::size_t>(items_[n].column);
        const juce::Rectangle<int> cell(
            area.getX() + static_cast<int>(column) * (width + column_gap),
            area.getY() + down[column] * cell_pitch, width, cell_pitch);
        ++down[column];
        if (cells_[n]) {
            cells_[n]->setBounds(cell);
        } else {
            (items_[n].what == What::press ? press_ : reseed_)
                .setBounds(cell.withSizeKeepingCentre(width, 26));
        }
    }
    int bottom = area.getY() + *std::ranges::max_element(down) * cell_pitch;
    if (follower) {
        // Under Level and Bias, where there is room.
        trace_.setBounds(area.getX() + (count - 1) * (width + column_gap),
                         area.getY() + down.back() * cell_pitch + 4, width, 2 * cell_pitch);
    }
    if (selected_macro() != nullptr) {
        set_default_.setBounds(area.getX(), bottom + 4, width, 26);
        bottom += cell_pitch;
    }
    for (const auto& note : notes_) {
        if (view_.selected && std::holds_alternative<engine::NoteValueSource>(*view_.selected)) {
            note->setBounds(area.getX(), bottom, area.getWidth(), 32);
            bottom += 34;
        }
    }
    if (envelope) {
        bottom = std::max(bottom, envelope_.getBottom());
    }
    if (clip_curve_.isVisible()) {
        const int height = std::clamp(settings_view_.getHeight() - bottom - 10,
                                      ClipCurves::row_height + ClipCurves::least_curve,
                                      ClipCurves::row_height + 140);
        clip_curve_.setBounds(area.getX(), bottom + 6, area.getWidth(), height);
        bottom += height + 10;
    }
    about_.setBounds(area.getX(), bottom + 2, area.getWidth(), 40);
    if (modulator == nullptr) {
        bottom += 44;
    }
    settings_.setSize(settings_.getWidth(), bottom);
}

void ModulationView::layout_amounts()
{
    amounts_list_.setSize(std::max(0, amounts_view_.getWidth() - scroll_bar_width),
                          static_cast<int>(amounts_.size()) * row_pitch);
    // The names have the room of the voices where no mapping says anything of them.
    const bool voiced = std::ranges::any_of(amounts_, [](const auto& row) {
        return row->voices.isVisible() || row->lateness.isVisible();
    });
    const bool pitched =
        std::ranges::any_of(amounts_, [](const auto& row) { return row->octaves.isVisible(); });
    int y = 0;
    for (const auto& row : amounts_) {
        auto area = juce::Rectangle<int>(0, y, amounts_list_.getWidth(), row_pitch).reduced(2, 4);
        y += row_pitch;
        const auto from_right = [&area](int width) {
            const auto part = area.removeFromRight(width);
            area.removeFromRight(6);
            return part;
        };
        row->remove.setBounds(from_right(24));
        auto voices = voiced ? from_right(62) : juce::Rectangle<int>();
        if (row->lateness.isVisible()) {
            // One over the other, unless it stands alone.
            row->lateness.setBounds(row->voices.isVisible()
                                        ? voices.removeFromBottom(voices.getHeight() / 2)
                                        : voices);
        }
        row->voices.setBounds(voices);
        row->plus.setBounds(from_right(26));
        row->polarity.setBounds(from_right(62));
        row->curve.setBounds(from_right(48));
        auto strength = from_right(122);
        if (row->strength) {
            row->strength->setBounds(strength);
            row->moved.map.setBounds(strength);
        } else if (row->minimum) {
            row->minimum->setBounds(strength.removeFromLeft(58));
            row->maximum->setBounds(strength.removeFromRight(58));
        } else {
            row->says_octaves.setBounds(strength);
        }
        auto mode = from_right(pitched ? 92 + 54 : 92);
        row->offset.setBounds(mode.removeFromLeft(46));
        row->range.setBounds(mode.removeFromLeft(46));
        row->octaves.setBounds(mode);
        if (row->moved.tag.isVisible()) {
            row->moved.tag.setBounds(from_right(row->moved.tag.wanted_width()));
        }
        row->destination.setBounds(area);
    }
}

} // namespace evenflow::app
