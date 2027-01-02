// SPDX-License-Identifier: AGPL-3.0-or-later

#include "mixer_view.hpp"
#include "monitor_names.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include "tap_points.hpp"
#include "track_text.hpp"

#include <evenflow/app/grid_columns.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

namespace layout = grid_layout;

namespace {

constexpr int refreshes_per_second = 30;
constexpr int number_height = 24; // the volume's, over its fader
constexpr int pre_width = 32;
constexpr int beside_width = 34; // the button at the end of a row
constexpr int monitor_width = 40;
constexpr int macro_name_width = 22;
constexpr int hide_width = 38;

constexpr const char* no_input = "No input";

juce::String default_output(const MixerModel::OutputView& view)
{
    return view.group.empty() ? juce::String("Main") : utf8(view.group);
}

} // namespace

// What is behind the strips.
class MixerView::Frames final : public juce::Component {
public:
    explicit Frames(MixerView& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::panel));
        for (const auto& strip : owner_.strips_) {
            if (strip->pane != nullptr && strip->pane->strips.get() == this) {
                g.fillRect(strip->x, 2, strip->width, getHeight() - 4);
            }
        }
    }

private:
    MixerView& owner_;
};

// What the rows are, once for all strips, at their left.
class MixerView::RowNames final : public juce::Component {
public:
    explicit RowNames(MixerView& owner) : owner_(owner) { setTitle("Rows"); }

    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::muted));
        g.setFont(parts::font(look::usual_text));
        for (std::size_t n = 0; n < owner_.rows_.size(); ++n) {
            const bool with_button = owner_.hides_with(n) != nullptr;
            g.drawFittedText(owner_.row_name(owner_.rows_[n]),
                             {10, static_cast<int>(n) * strip_row_height,
                              getWidth() - 12 - (with_button ? hide_width + 6 : 0), strip_row_height},
                             juce::Justification::centredLeft, 1, 0.8F);
        }
    }

private:
    MixerView& owner_;
};

MixerView::Strip::Strip()
    : pan(MixerModel::pan_control()),
      delay(MixerModel::delay_control(engine::TrackDelay::Unit::ms, engine::TrackDelay::max_ms))
{
    delay.setSliderStyle(juce::Slider::LinearBar);
    delay.setTooltip("How much later this track is heard, or earlier below 0 "
                     "(double-click for none)");
    delay.setScrollWheelEnabled(false);
    // A new delay compiles the Project again: once, as the drag ends.
    delay.setChangeNotificationOnlyOnRelease(true);
    delay_unit.setTooltip("The unit of the delay: ms or samples. Click for the other");
    delay_unit.setMouseClickGrabsKeyboardFocus(false);
    pan.setSliderStyle(juce::Slider::LinearHorizontal);
    pan.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    pan.set_tells_now(true);
    pan.setTooltip("Pan: negative is left, positive is right (double-click to centre)");
    // The wheel scrolls the strips, and this comes under the pointer as it does.
    pan.setScrollWheelEnabled(false);
    cue.setTooltip("Sends this track to the cue output too, before its volume and mute. Main "
                   "stays as it is");
    side_a.setTooltip("Puts this track on side A of the crossfader, or off it again");
    side_b.setTooltip("Puts this track on side B of the crossfader, or off it again");
    side_a.setConnectedEdges(juce::Button::ConnectedOnRight);
    side_b.setConnectedEdges(juce::Button::ConnectedOnLeft);
    for (juce::TextButton* const button : {&cue, &side_a, &side_b}) {
        button->setMouseClickGrabsKeyboardFocus(false);
    }
    // Space plays and stops the Transport even after a click on these.
    output.setTooltip("Where this track's audio goes");
    output.setMouseClickGrabsKeyboardFocus(false);
    input.setTooltip("The input of the audio device, or the track, whose audio this track takes in");
    input.setMouseClickGrabsKeyboardFocus(false);
    tap.setTooltip("Where the audio is taken from that track");
    tap.setMouseClickGrabsKeyboardFocus(false);
    tap.offer(tap_names(), 1);
    monitor.setTooltip("When what this track takes in is heard. Auto: while the track is armed "
                       "and no clip of it sounds. On: always. Off: never");
    monitor.setMouseClickGrabsKeyboardFocus(false);
    pan_modulation.map.setTooltip("Modulates this pan with the CV picked");
}

MixerView::SendRow::SendRow(engine::TrackId to_return)
    : to(to_return), level(MixerModel::send_control())
{
    pre.setTooltip("Post: the Send takes what the volume and pan let through. "
                   "Pre: it takes what the chain gives, whatever they are");
    pre.setMouseClickGrabsKeyboardFocus(false);
    level.setSliderStyle(juce::Slider::LinearHorizontal);
    level.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    level.set_tells_now(true);
    level.setTooltip("How much goes to this Return (double-click for nothing)");
    level.setScrollWheelEnabled(false);
    modulated.map.setTooltip("Modulates this Send with the CV picked");
}

MixerView::MixerView(MixerModel& model, InputModel& inputs, GridModel& grid,
                     ModulationModel& modulation, SharedScroll& scroll)
    : model_(model), inputs_(inputs), grid_(grid), modulation_(modulation), shared_(scroll)
{
    for (Pane* const pane : {&tracks_, &pinned_}) {
        pane->strips = std::make_unique<Frames>(*this);
        pane->clip.addAndMakeVisible(*pane->strips);
        pane->rows_clip.addAndMakeVisible(pane->rows);
        pane->clip.addAndMakeVisible(pane->rows_clip);
        addAndMakeVisible(pane->clip);
        // Only what is in them takes the mouse: the rows lie over the strips.
        pane->rows_clip.setInterceptsMouseClicks(false, true);
        pane->rows.setInterceptsMouseClicks(false, true);
    }
    names_ = std::make_unique<RowNames>(*this);
    names_clip_.addAndMakeVisible(*names_);
    addAndMakeVisible(names_clip_);

    main_ = std::make_unique<Strip>();
    main_->volume.setTooltip("Main volume (double-click to reset to 0 dB)");
    name_controls(*main_, "Main");
    main_->volume.onValueChange = [this] {
        model_.set_main_volume_db(MixerModel::volume_from_control(main_->volume.getValue()),
                                  main_->volume.gesture());
    };
    main_->meter.on_clear_clip = [this] { model_.reset_main_clip(); };
    addAndMakeVisible(main_->volume);
    addAndMakeVisible(main_->meter); // over the fader's empty side
    main_->volume_modulation.map.onClick = [this] { say(modulation_.click_main_volume()); };
    addChildComponent(main_->volume_modulation.tag);
    addChildComponent(main_->volume_modulation.map);
    for (const char* const kind : {"sends", "inputs", "outputs", "delays", "macros", "crossfader"}) {
        hide_.try_emplace(kind);
    }
    for (auto& [kind, button] : hide_) {
        button.setButtonText("Hide");
        button.setTitle("Hide " + juce::String(kind));
        button.setTooltip("Hides this on all strips. \"Hidden rows\" shows it again");
        button.setMouseClickGrabsKeyboardFocus(false);
        button.onClick = [this, which = kind] {
            hidden_.insert(which);
            rows_changed();
        };
        names_->addChildComponent(button);
    }
    addChildComponent(hide_.at("crossfader")); // its row does not scroll
    show_hidden_.setTooltip("The rows that are hidden: choose one to show it");
    show_hidden_.setMouseClickGrabsKeyboardFocus(false);
    show_hidden_.onClick = [this] { offer_hidden(); };
    addChildComponent(show_hidden_);
    all_rows_.setTooltip("Gives the rows of the strips room, before the Grid and the area below");
    all_rows_.setMouseClickGrabsKeyboardFocus(false);
    all_rows_.onClick = [this] {
        if (on_all_rows) {
            on_all_rows(!all_rows_.getToggleState());
        }
    };
    addChildComponent(all_rows_);
    vbar_.setAutoHide(false);
    vbar_.setTitle("Strips");
    vbar_.addListener(this);
    addChildComponent(vbar_);

    shared_.add(*this);
    sync_strips();
    show_state();
    startTimerHz(refreshes_per_second);
}

MixerView::~MixerView()
{
    stopTimer();
    shared_.remove(*this);
}

void MixerView::told(const std::string& message) const
{
    if (on_message) {
        on_message(message);
    }
}

void MixerView::say(const std::string& refusal) const
{
    if (!refusal.empty()) {
        told(refusal);
    }
}

void MixerView::offer_hidden()
{
    juce::PopupMenu menu;
    const juce::Component::SafePointer<MixerView> self(this);
    for (const auto& [kind, name] : {std::pair{"sends", "Sends"}, {"inputs", "Inputs"},
                                     {"outputs", "Outputs"}, {"delays", "Delays"},
                                     {"macros", "Macros"},
                                     {"crossfader", "Cue and crossfader"}}) {
        if (hidden_.contains(kind)) {
            menu.addItem(name, [self, which = std::string(kind)] {
                if (self != nullptr) {
                    self->hidden_.erase(which);
                    self->rows_changed();
                }
            });
        }
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(show_hidden_));
}

void MixerView::hide_rows(const std::set<std::string>& hidden)
{
    hidden_ = hidden;
    rows_changed();
}

void MixerView::show_all_rows(bool all)
{
    all_rows_.setToggleState(all, juce::dontSendNotification);
}

int MixerView::wanted_height() const
{
    // Asked before the strips are told of the layout: what Perform wants is known.
    return strip_height_for(strip_rows(content_, hidden_).size(), sides_height(false));
}

int MixerView::sides_height(bool perform) const
{
    return !shows_sides() ? 0 : perform ? strip_sides_height_in_perform : strip_sides_height;
}

void MixerView::show_sides()
{
    if (hidden_.erase("crossfader") > 0) {
        rows_changed();
    }
}

std::vector<StripRow> MixerView::rows_now() const
{
    // In Perform a strip is level, Mute and Solo (UI-100).
    return large() ? std::vector<StripRow>{} : strip_rows(content_, hidden_);
}

void MixerView::rows_changed()
{
    rows_ = rows_now();
    if (on_height_changed) {
        on_height_changed();
    }
    resized(); // also where the window gives it the height it had
    repaint();
    names_->repaint();
}

juce::TextButton* MixerView::hides_with(std::size_t row)
{
    using Kind = StripRow::Kind;
    const auto button = [this](const char* kind) { return &hide_.at(kind); };
    if (rows_[row].place != 0) {
        return nullptr;
    }
    switch (rows_[row].kind) {
        case Kind::send: return button("sends");
        case Kind::input: return button("inputs");
        case Kind::output: return button("outputs");
        case Kind::delay: return button("delays");
        case Kind::macro: return button("macros");
        case Kind::pan:
        case Kind::taken_at: break;
    }
    return nullptr;
}

juce::String MixerView::row_name(const StripRow& row) const
{
    using Kind = StripRow::Kind;
    switch (row.kind) {
        case Kind::pan: return "Pan";
        case Kind::send:
            return "To " + (row.place < send_names_.size() ? send_names_[row.place] : juce::String());
        case Kind::input: return "Input";
        case Kind::taken_at:
            return std::ranges::any_of(strips_, [](const auto& strip) { return strip->has_tap; })
                       ? "Taken at"
                       : "Monitor";
        case Kind::output: return "Output";
        case Kind::delay: return "Delay";
        case Kind::macro: return "Macro " + juce::String(static_cast<int>(row.place) + 1);
    }
    return {};
}

int MixerView::view_width() const
{
    return plan_.tracks_width + 2 * layout::track_gap;
}

void MixerView::name_controls(Strip& strip, const juce::String& track)
{
    strip.name(track);
    strip.pan.setTitle(track + " pan");
    strip.output.setTitle(track + " output");
    strip.input.setTitle(track + " input");
    strip.tap.setTitle(track + " input tap point");
    strip.monitor.setTitle(track + " input monitor");
    strip.waits.setTitle(track + " waits");
    strip.delay.setTitle(track + " delay");
    strip.delay_unit.setTitle(track + " delay unit");
    strip.cue.setTitle(track + " cue");
    strip.side_a.setTitle(track + " side A");
    strip.side_b.setTitle(track + " side B");
    strip.pan_modulation.map.setTitle("Map " + track + " pan");
}

void MixerView::make_routing(Strip& s, engine::TrackId track)
{
    const auto position = [this, track] { return model_.track_position(track); };
    s.output.on_open = [this, position, &s] {
        if (const auto at = position()) {
            offer_outputs(s, *at);
        }
    };
    s.output.on_choice = [this, position, &s] {
        const auto item = static_cast<std::size_t>(s.output.getSelectedId() - 1);
        const auto at = position();
        if (at && item < s.outputs.size()) {
            model_.set_output(*at, s.outputs[item]);
        }
    };
    s.input.on_open = [this, position, &s] {
        if (const auto at = position()) {
            offer_inputs(s, *at);
        }
    };
    s.input.on_choice = [this, position, &s] {
        const auto item = static_cast<std::size_t>(s.input.getSelectedId() - 1);
        const auto at = position();
        const auto view = at ? model_.strip(*at).input : std::nullopt;
        if (view && item < s.inputs.size()) {
            const engine::AudioInput& input = s.inputs[item];
            if (input.main) {
                model_.set_main_input(*at);
            } else if (!input.hardware.empty()) {
                model_.set_hardware_input(*at, input.hardware);
            } else if (input.output) {
                model_.set_input(*at, *input.track, *input.output);
            } else {
                model_.set_input(*at, input.track, view->chosen.tap);
            }
            show_state();
        }
    };
    s.tap.on_choice = [this, position, &s] {
        const auto item = static_cast<std::size_t>(s.tap.getSelectedId() - 1);
        const auto at = position();
        const auto view = at ? model_.strip(*at).input : std::nullopt;
        if (view && item < taps.size()) {
            model_.set_input(*at, view->chosen.track, taps[item].point);
        }
    };
    s.monitor.onClick = [this, position, track, &s] {
        const auto at = position();
        const auto view = at ? model_.strip(*at).input : std::nullopt;
        if (!view) {
            return;
        }
        juce::PopupMenu menu;
        if (!view->waits.empty()) {
            menu.addSectionHeader("Heard later: " + utf8(view->waits));
        }
        for (const auto& [monitor, name] : monitors) {
            menu.addItem(name, true, monitor == view->chosen.monitor,
                         [self = juce::Component::SafePointer<MixerView>(this), track, wanted = monitor] {
                             if (self == nullptr) {
                                 return;
                             }
                             if (const auto now = self->model_.track_position(track)) {
                                 self->model_.set_input_monitor(*now, wanted);
                                 self->show_state();
                             }
                         });
        }
        menu.addSeparator();
        menu.addItem("Placed as heard", true, view->as_heard,
                     [self = juce::Component::SafePointer<MixerView>(this), track,
                      wanted = !view->as_heard] {
                         if (self == nullptr) {
                             return;
                         }
                         if (const auto now = self->model_.track_position(track)) {
                             self->model_.set_placed_as_heard(*now, wanted);
                             self->show_state();
                         }
                     });
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(s.monitor));
    };
    s.pane->rows.addChildComponent(s.input);
    s.pane->rows.addChildComponent(s.tap);
    s.pane->rows.addChildComponent(s.monitor);
    s.pane->rows.addChildComponent(s.waits);
    s.pane->rows.addChildComponent(s.output);
}

void MixerView::make_sides(Strip& s, engine::TrackId track)
{
    const auto on_click = [this, track](juce::TextButton& button, const auto& change) {
        button.onClick = [this, track, change] {
            if (const auto at = model_.track_position(track)) {
                change(*at);
                show_state();
            }
        };
    };
    using Side = engine::CrossfadeSide;
    on_click(s.cue, [this](std::size_t at) { model_.toggle_cue(at); });
    on_click(s.side_a, [this](std::size_t at) { model_.toggle_side(at, Side::a); });
    on_click(s.side_b, [this](std::size_t at) { model_.toggle_side(at, Side::b); });
    for (juce::TextButton* const button : {&s.cue, &s.side_a, &s.side_b}) {
        s.pane->strips->addChildComponent(button);
    }
}

void MixerView::show_sides(Strip& strip, const MixerModel::StripView& view) const
{
    const bool shown = shows_sides() && !view.only_voltages;
    strip.cue.setVisible(shown && content_.cue);
    strip.side_a.setVisible(shown);
    strip.side_b.setVisible(shown);
    const auto light = [](juce::TextButton& button, bool on) {
        button.setToggleState(on, juce::dontSendNotification);
    };
    light(strip.cue, view.cued);
    light(strip.side_a, view.side == engine::CrossfadeSide::a);
    light(strip.side_b, view.side == engine::CrossfadeSide::b);
}

void MixerView::make_delay(Strip& s, engine::TrackId track)
{
    const auto position = [this, track] { return model_.track_position(track); };
    s.delay.onValueChange = [this, position, &s] {
        if (const auto at = position()) {
            model_.set_delay(*at, s.delay.getValue());
        }
    };
    s.delay_unit.onClick = [this, position, &s] {
        if (const auto at = position()) {
            using Unit = engine::TrackDelay::Unit;
            model_.set_delay_unit(*at, s.delay_shown == Unit::ms ? Unit::samples : Unit::ms);
            show_state();
        }
    };
    s.pane->rows.addChildComponent(s.delay);
    s.pane->rows.addChildComponent(s.delay_unit);
}

void MixerView::show_delay(Strip& strip, const engine::TrackDelay& delay)
{
    if (delay.unit != strip.delay_shown) {
        strip.delay_shown = delay.unit;
        strip.delay.set_spec(MixerModel::delay_control(delay.unit, model_.delay_limit(delay.unit)));
        strip.delay_unit.setButtonText(delay.unit == engine::TrackDelay::Unit::ms ? "ms"
                                                                                  : "smp");
    }
    strip.delay.follow(delay.amount);
}

void MixerView::make_strip(Strip& s, engine::TrackId track)
{
    // The strip is for a track, not a position: each control looks the
    // track up when used, and does nothing if it has gone.
    const auto position = [this, track] { return model_.track_position(track); };
    s.work(track, {model_, inputs_, modulation_, [this](const std::string& message) { told(message); },
                   [this] {
                       sync_strips();
                       show_state(); // the others' Solo buttons follow at once
                   }});
    s.pan.onValueChange = [this, position, &s] {
        if (const auto at = position()) {
            say(model_.set_pan(*at, MixerModel::pan_from_control(s.pan.getValue()),
                               s.pan.gesture()));
        }
    };
    make_routing(s, track);
    make_delay(s, track);
    make_sides(s, track);
    s.pan_modulation.map.onClick = [this, track] { told(modulation_.click_track_pan(track)); };
    s.add_to(*s.pane->strips);
    s.pane->strips->addChildComponent(s.frozen);
    s.pane->rows.addAndMakeVisible(s.pan);
    s.pane->rows.addChildComponent(s.pan_modulation.tag);
    s.pane->rows.addChildComponent(s.pan_modulation.map);
}

void MixerView::make_send(SendRow& row, engine::TrackId track, juce::Component& home)
{
    // As for the strip: both tracks are looked up when a control is used.
    const auto change = [this, track, to = row.to](const auto& set) {
        const auto at = model_.track_position(track);
        if (at && model_.track_position(to)) {
            set(*at);
        }
    };
    row.level.onValueChange = [this, change, &row] {
        change([&](std::size_t at) {
            say(model_.set_send_level(at, row.to,
                                      MixerModel::volume_from_control(row.level.getValue()),
                                      row.level.gesture()));
        });
    };
    row.pre.onClick = [this, change, &row] {
        change([&](std::size_t at) {
            model_.set_send_pre_fader(at, row.to, !row.pre.getToggleState());
        });
        show_state();
    };
    row.modulated.map.onClick = [this, track, to = row.to] { told(modulation_.click_track_send(track, to)); };
    home.addChildComponent(row.pre);
    home.addChildComponent(row.level);
    home.addChildComponent(row.modulated.tag);
    home.addChildComponent(row.modulated.map);
}

bool MixerView::sync_sends(Strip& strip, engine::TrackId track,
                           const std::vector<MixerModel::SendView>& sends)
{
    if (std::ranges::equal(strip.sends, sends, {}, [](const auto& row) { return row->to; },
                           &MixerModel::SendView::to)) {
        return false;
    }
    std::vector<std::unique_ptr<SendRow>> rows;
    for (const MixerModel::SendView& send : sends) {
        const auto old = std::ranges::find_if(
            strip.sends, [&send](const auto& row) { return row != nullptr && row->to == send.to; });
        if (old != strip.sends.end()) {
            rows.push_back(std::move(*old));
            continue;
        }
        rows.push_back(std::make_unique<SendRow>(send.to));
        make_send(*rows.back(), track, strip.pane->rows);
    }
    strip.sends = std::move(rows);
    return true;
}

bool MixerView::show_send(SendRow& row, const MixerModel::SendView& view,
                          const juce::String& track)
{
    const juce::String title = track + " send to " + utf8(view.name);
    row.level.setTitle(title);
    row.pre.setTitle(title + " pre-fader");
    row.modulated.map.setTitle("Map " + title);
    row.pre.setToggleState(view.pre_fader, juce::dontSendNotification);
    row.pre.setButtonText(view.pre_fader ? "Pre" : "Post");
    const ControlModulation moved = view.modulation.in_units(
        [](double db) { return MixerModel::control_from_volume(db); });
    row.level.follow(moved.shown(MixerModel::control_from_volume(view.level_db)));
    return row.modulated.show(
        row.level, moved, [&row](double level) { return row.level.getTextFromValue(level); },
        modulation_.mapping() && row.level.isVisible());
}

MixerView::MacroRow::MacroRow(engine::MacroId of)
    : macro(of), value(ModulationModel::macro_control())
{
    name.setFont(parts::font(look::smallest_text));
    name.setBorderSize({});
    value.setSliderStyle(juce::Slider::LinearHorizontal);
    value.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    value.set_tells_now(true);
    value.setTooltip("A Macro of the first Stack in this track's chain (double-click to reset)");
    value.setScrollWheelEnabled(false);
    modulated.map.setTooltip("Modulates this Macro with the CV picked");
}

bool MixerView::sync_macros(Strip& strip, const std::vector<ModulationModel::MacroView>& macros)
{
    if (std::ranges::equal(strip.macros, macros, {}, [](const auto& row) { return row->macro; },
                           &ModulationModel::MacroView::id)) {
        return false;
    }
    std::vector<std::unique_ptr<MacroRow>> rows;
    for (const ModulationModel::MacroView& macro : macros) {
        const auto old = std::ranges::find_if(strip.macros, [&macro](const auto& row) {
            return row != nullptr && row->macro == macro.id;
        });
        if (old != strip.macros.end()) {
            rows.push_back(std::move(*old));
            continue;
        }
        MacroRow& row = *rows.emplace_back(std::make_unique<MacroRow>(macro.id));
        row.value.onValueChange = [this, &row] {
            say(modulation_.set_macro_value(row.macro, row.value.getValue(), row.value.gesture()));
        };
        row.modulated.map.onClick = [this, id = macro.id] { told(modulation_.click_macro(id)); };
        strip.pane->rows.addChildComponent(row.name);
        strip.pane->rows.addChildComponent(row.value);
        strip.pane->rows.addChildComponent(row.modulated.tag);
        strip.pane->rows.addChildComponent(row.modulated.map);
    }
    strip.macros = std::move(rows);
    return true;
}

bool MixerView::show_macro(MacroRow& row, const ModulationModel::MacroView& view,
                           const juce::String& track)
{
    const juce::String title = track + " Macro " + utf8(view.name);
    row.name.setTooltip(utf8(view.name));
    row.name.setColour(juce::Label::textColourId,
                       view.colour ? juce::Colour(view.colour->red, view.colour->green,
                                                  view.colour->blue)
                                   : parts::to_juce(look::source_colour(look::Source::macro)));
    row.name.setTitle(title + " name");
    row.value.setTitle(title);
    row.modulated.map.setTitle("Map " + title);
    if (row.default_value != view.default_value) {
        row.default_value = view.default_value;
        row.value.set_spec(ModulationModel::macro_control(view.default_value));
    }
    const ControlModulation moved = view.modulation.in_units(
        [](double value) { return 100.0 * value; });
    row.value.follow(moved.shown(view.value));
    return row.modulated.show(
        row.value, moved, [&row](double value) { return row.value.getTextFromValue(value); },
        modulation_.mapping() && row.value.isVisible());
}

void MixerView::sync_strips()
{
    const auto tracks = model_.shown_track_ids();
    if (tracks == ids_ && strips_.size() == tracks.size()) {
        return;
    }
    // Each strip stays with its track; one gets its strip when it gets a column
    // in the Grid, and loses it with that (GRP-5).
    std::vector<std::unique_ptr<Strip>> strips;
    for (const engine::TrackId track : tracks) {
        const auto old = std::ranges::find(ids_, track);
        if (old != ids_.end()) {
            strips.push_back(std::move(strips_[static_cast<std::size_t>(old - ids_.begin())]));
            continue;
        }
        auto strip = std::make_unique<Strip>();
        const auto at = model_.track_position(track);
        strip->is_return = at && grid_.is_return(*at);
        strip->pane = strip->is_return ? &pinned_ : &tracks_;
        make_strip(*strip, track);
        strips.push_back(std::move(strip));
    }
    strips_ = std::move(strips); // the dropped ones go, and leave the view with them
    ids_ = tracks;
    for (std::size_t n = 0; n < strips_.size(); ++n) {
        const auto at = model_.track_position(ids_[n]);
        strips_[n]->is_group = at && grid_.is_group(*at);
    }
    resized();
    show_state();
}

void MixerView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    g.setColour(parts::to_juce(look::panel));
    g.fillRect(main_frame());
    g.setColour(parts::to_juce(look::line));
    g.fillRect(plan_.pinned_x - 7, 0, 1, getHeight());
    g.setColour(parts::to_juce(look::muted));
    g.setFont(parts::font(look::usual_text));
    g.drawText("Volume", plan_.scenes_x + 10, 2, plan_.scenes_width - 10, number_height,
               juce::Justification::centredLeft);
    if (strip_plan_.sides_height > 0) {
        g.drawFittedText(content_.cue ? "Cue, A or B" : "A or B",
                         {plan_.scenes_x + 10, strip_plan_.sides_y(),
                          plan_.scenes_width - 12 - hide_width - 6, strip_plan_.sides_height - 2},
                         juce::Justification::centredLeft, 1, 0.8F);
    }
}

juce::Rectangle<int> MixerView::main_frame() const
{
    return {plan_.pinned_column_x(plan_.returns_seen), 2, plan_.pinned_column, getHeight() - 4};
}

void MixerView::layout_main()
{
    layout_level(*main_, main_frame().withY(0).withHeight(strip_plan_.level_height).reduced(6, 0));
}

void MixerView::layout_level(Strip& strip, juce::Rectangle<int> area)
{
    area.removeFromTop(2);
    area.removeFromBottom(5);
    strip.place_level(area);
    strip.frozen.setBounds(strip.meter.getBounds().translated(-17, 0).withWidth(16));
}

void MixerView::layout(Strip& strip, int x, int width)
{
    using Kind = StripRow::Kind;
    strip.x = x;
    strip.width = width;
    const StripPlaces places = strip_as_column(width, strip_plan_, rows_.size(), strip.can_arm(), content_.cue);
    const auto at = [x](const FrameArea& part, int down) {
        return juce::Rectangle<int>(x + part.x, part.y - down, part.width, part.height);
    };
    layout_level(strip, at(places.level, 0));
    strip.place_buttons(at(places.mute, 0), at(places.solo, 0), at(places.arm, 0));
    strip.cue.setBounds(at(places.cue, 0));
    strip.side_a.setBounds(at(places.side_a, 0));
    strip.side_b.setBounds(at(places.side_b, 0));

    const auto shown = [this](Kind kind) {
        return std::ranges::find(rows_, kind, &StripRow::kind) != rows_.end();
    };
    strip.shows_inputs = shown(Kind::input);
    strip.output.setVisible(shown(Kind::output));
    strip.delay.setVisible(shown(Kind::delay));
    strip.delay_unit.setVisible(shown(Kind::delay));
    for (const auto& send : strip.sends) {
        send->level.setVisible(shown(Kind::send));
        send->pre.setVisible(shown(Kind::send));
    }
    for (const auto& macro : strip.macros) {
        macro->name.setVisible(shown(Kind::macro));
        macro->value.setVisible(shown(Kind::macro));
    }
    for (std::size_t n = 0; n < rows_.size(); ++n) {
        auto area = at(places.rows[n], strip_plan_.rows_y()).reduced(0, 1);
        const auto end = [&area](int wide) {
            const auto button = area.removeFromRight(wide);
            area.removeFromRight(4);
            return button;
        };
        const std::size_t place = rows_[n].place;
        switch (rows_[n].kind) {
            case Kind::pan:
                strip.pan_modulation.place(strip.pan, area);
                break;
            case Kind::send:
                if (place < strip.sends.size()) {
                    strip.sends[place]->pre.setBounds(end(pre_width));
                    strip.sends[place]->modulated.place(strip.sends[place]->level, area);
                }
                break;
            case Kind::input: strip.input.setBounds(area); break;
            case Kind::taken_at:
                strip.monitor.setBounds(end(monitor_width));
                strip.tap.setBounds(area);
                strip.waits.setBounds(area);
                break;
            case Kind::output: strip.output.setBounds(area); break;
            case Kind::delay:
                strip.delay_unit.setBounds(end(beside_width));
                strip.delay.setBounds(area);
                break;
            case Kind::macro:
                if (place < strip.macros.size()) {
                    MacroRow& macro = *strip.macros[place];
                    macro.name.setText("M" + juce::String(static_cast<int>(place) + 1),
                                       juce::dontSendNotification);
                    macro.name.setBounds(area.removeFromLeft(macro_name_width));
                    macro.modulated.place(macro.value, area);
                }
                break;
        }
    }
}

void MixerView::show_output(Strip& strip, const MixerModel::OutputView& view)
{
    using Kind = engine::AudioOutput::Kind;
    strip.output.show_text([&view] {
        switch (view.chosen.kind) {
            case Kind::hardware:
                return utf8(view.chosen.hardware) + (view.found ? "" : " (missing)");
            case Kind::track: return utf8(view.track);
            case Kind::sends_only: return juce::String("Sends only");
            case Kind::main_or_group: break;
        }
        return default_output(view);
    }());
}

void MixerView::offer_outputs(Strip& strip, std::size_t track)
{
    using engine::AudioOutput;
    const MixerModel::OutputView view = model_.strip(track).output;
    juce::StringArray items;
    std::vector<AudioOutput> outputs;
    std::vector<int> barred;
    const auto add = [&](const juce::String& text, AudioOutput output, const std::string& loop) {
        items.add(with_loop(text, loop));
        outputs.push_back(std::move(output));
        if (!loop.empty()) {
            barred.push_back(items.size());
        }
    };
    add(default_output(view), {}, model_.default_output_loop(track));
    for (const std::string& name : view.hardware) {
        add(utf8(name), AudioOutput::to_hardware(name), {});
    }
    if (!view.found) {
        add(utf8(view.chosen.hardware) + " (missing)", view.chosen, {});
    }
    for (const TrackChoice& to : model_.output_tracks(track)) {
        add(utf8(to.name), AudioOutput::to_track(to.id), to.loop);
    }
    add("Sends only", AudioOutput::sends_only(), {});
    const auto chosen = std::ranges::find(outputs, view.chosen);
    if (strip.output.offer(items, static_cast<int>(chosen - outputs.begin()) + 1, barred)) {
        strip.outputs = std::move(outputs);
    }
}

void MixerView::show_input(Strip& strip, const std::optional<MixerModel::InputView>& view)
{
    const bool shown = view && strip.shows_inputs;
    strip.input.setVisible(shown);
    // Only what comes from a track has a tap point.
    strip.has_tap = view && view->chosen.track && !view->chosen.output;
    // Main is never heard through the track (TRK-33).
    strip.monitor.setVisible(shown && view->chosen.is_chosen() && !view->chosen.main);
    strip.tap.setVisible(shown && strip.has_tap);
    if (!view) {
        return;
    }
    strip.input.show_text(view->chosen.is_chosen()
                              ? utf8(view->from) + (view->found ? "" : " (missing)")
                              : juce::String(no_input));
    strip.input.show_missing(!view->found);
    strip.monitor.setButtonText(name_of(view->chosen.monitor));
    // Where a hardware input has no tap point.
    strip.waits.setVisible(shown && !strip.has_tap && !view->waits_in_all.empty());
    strip.waits.setText(view->waits_in_all, juce::dontSendNotification);
    strip.waits.setTooltip("What is played live is heard later: " + utf8(view->waits));
    strip.tap.follow(tap_item(view->chosen.tap));
}

void MixerView::offer_inputs(Strip& strip, std::size_t track)
{
    const auto view = model_.strip(track).input;
    if (!view) {
        return;
    }
    juce::StringArray items{no_input};
    std::vector<engine::AudioInput> inputs(1);
    std::vector<int> barred;
    const auto add_hardware = [&](const std::string& name, const char* note) {
        items.add(utf8(name) + note);
        inputs.push_back({.hardware = name});
    };
    for (const std::string& name : view->hardware) {
        add_hardware(name, "");
    }
    if (!view->found) {
        add_hardware(view->chosen.hardware, " (missing)");
    }
    items.add("Main");
    inputs.push_back({.main = true});
    for (const TrackChoice& from : model_.input_tracks(track)) {
        items.add(with_loop(utf8(from.name), from.loop));
        inputs.push_back({.track = from.id, .output = from.output});
        if (!from.loop.empty()) {
            barred.push_back(items.size());
        }
    }
    const auto chosen = std::ranges::find_if(inputs, [&view](const engine::AudioInput& input) {
        return input.track == view->chosen.track && input.output == view->chosen.output
               && input.hardware == view->chosen.hardware && input.main == view->chosen.main;
    });
    if (strip.input.offer(items, static_cast<int>(chosen - inputs.begin()) + 1, barred)) {
        strip.inputs = std::move(inputs);
    }
}

void MixerView::show_layout(WindowLayout wanted)
{
    const auto& sizes =
        wanted == WindowLayout::perform ? layout::perform_sizes : layout::build_sizes;
    if (sizes != sizes_) {
        sizes_ = sizes;
        rows_ = rows_now();
        resized();
        repaint();
    }
}

void MixerView::show_timeline(bool shown)
{
    if (shown != timeline_) {
        timeline_ = shown;
        tracks_.clip.setVisible(!shown);
        names_clip_.setVisible(!shown);
        resized();
    }
}

void MixerView::resized()
{
    std::vector<bool> groups;
    std::size_t returns = 0;
    for (const auto& strip : strips_) {
        if (strip->is_return) {
            ++returns;
        } else {
            groups.push_back(strip->is_group);
        }
    }
    // The same as the Grid's, so that each strip stands under its column.
    plan_ = layout::grid_plan(getWidth(), returns, sizes_);
    columns_ = layout::TrackColumns(groups, plan_);
    strip_plan_ = strip_plan(getHeight(), rows_.size(), sides_height(large()));
    const int rows_y = strip_plan_.rows_y();
    const int all_rows = static_cast<int>(rows_.size()) * strip_row_height;

    const int pitch = plan_.pinned_column + layout::track_gap;
    tracks_.clip.setBounds(plan_.tracks_x - layout::track_gap, 0, view_width(), getHeight());
    tracks_.strips->setSize(columns_.content_width(), getHeight());
    pinned_.clip.setBounds(plan_.pinned_column_x(0), 0,
                           static_cast<int>(plan_.returns_seen) * pitch, getHeight());
    pinned_.strips->setSize(static_cast<int>(returns) * pitch, getHeight());
    for (Pane* const pane : {&tracks_, &pinned_}) {
        pane->rows_clip.setBounds(0, rows_y, pane->clip.getWidth(), strip_plan_.rows_height);
        pane->rows.setSize(pane->strips->getWidth(), all_rows);
    }
    std::size_t column = 0;
    int place = 0;
    for (const auto& strip : strips_) {
        if (strip->is_return) {
            layout(*strip, place++ * pitch, plan_.pinned_column);
        } else {
            layout(*strip, columns_.x(column), columns_.width(column));
            ++column;
        }
    }
    // Main's has a level and nothing else.
    layout_main();

    names_clip_.setBounds(plan_.scenes_x, rows_y, plan_.scenes_width, strip_plan_.rows_height);
    names_->setSize(plan_.scenes_width, all_rows);
    for (auto& [kind, button] : hide_) {
        button.setVisible(false);
    }
    for (std::size_t n = 0; n < rows_.size(); ++n) {
        if (juce::TextButton* const button = hides_with(n)) {
            button->setBounds(plan_.scenes_width - hide_width - 6,
                              static_cast<int>(n) * strip_row_height + 1, hide_width,
                              strip_row_height - 2);
            button->setVisible(true);
        }
    }
    if (strip_plan_.sides_height > 0) {
        juce::TextButton& button = hide_.at("crossfader");
        button.setBounds(plan_.scenes_x + plan_.scenes_width - hide_width - 6, strip_plan_.sides_y(),
                         hide_width, strip_plan_.sides_height - 2);
        button.setVisible(!timeline_);
    }
    auto side = juce::Rectangle<int>(plan_.scenes_x, 0, plan_.scenes_width,
                                     strip_plan_.level_height + strip_buttons_height)
                    .reduced(6, 0);
    side.removeFromBottom(strip_buttons_height - number_height);
    all_rows_.setBounds(side.removeFromBottom(number_height));
    all_rows_.setVisible(!large() && !timeline_
                         && (strip_plan_.rows_height < all_rows || all_rows_.getToggleState()));
    side.removeFromBottom(4);
    show_hidden_.setBounds(side.removeFromBottom(number_height));
    show_hidden_.setVisible(!large() && !timeline_ && !hidden_.empty());

    vbar_.setBounds(plan_.bar_x - 1, rows_y, layout::scrollbar_width, strip_plan_.rows_height);
    vbar_.setRangeLimits(0.0, all_rows);
    scroll_y_ = layout::clamp_scroll(scroll_y_, all_rows, strip_plan_.rows_height);
    vbar_.setCurrentRange(scroll_y_, strip_plan_.rows_height, juce::dontSendNotification);
    vbar_.setVisible(!timeline_ && strip_plan_.rows_height > 0 && strip_plan_.rows_height < all_rows);
    tracks_.strips->repaint();
    pinned_.strips->repaint();
    apply_scroll();
}

void MixerView::apply_scroll()
{
    const int clamped = layout::clamp_scroll(shared_.x(), columns_.content_width(),
                                             view_width());
    if (clamped != shared_.x()) {
        shared_.set_x(clamped); // comes back here
        return;
    }
    const auto place = [this](Pane& pane, int x) {
        pane.strips->setTopLeftPosition(-x, 0);
        pane.rows.setTopLeftPosition(-x, -scroll_y_);
    };
    place(tracks_, shared_.x());
    place(pinned_, static_cast<int>(shared_.first_return())
                       * (plan_.pinned_column + layout::track_gap));
    names_->setTopLeftPosition(0, -scroll_y_);
}

void MixerView::scrollBarMoved(juce::ScrollBar*, double new_start)
{
    scroll_y_ = layout::clamp_scroll(static_cast<int>(std::lround(new_start)),
                                     tracks_.rows.getHeight(), strip_plan_.rows_height);
    apply_scroll();
}

void MixerView::scroll_moved()
{
    // A track just added may be what is scrolled to: without its strip, the
    // strips would be too narrow and would hold the scroll short of it.
    sync_strips();
    apply_scroll();
}

void MixerView::mouseWheelMove(const juce::MouseEvent& event,
                               const juce::MouseWheelDetails& wheel)
{
    // Up and down where there is more than fits, else sideways, as the Grid does.
    constexpr float pixels_per_wheel_unit = 120.0f;
    if (vbar_.isVisible() && !event.mods.isShiftDown()
        && std::abs(wheel.deltaY) >= std::abs(wheel.deltaX)) {
        vbar_.setCurrentRangeStart(
            vbar_.getCurrentRangeStart()
            - static_cast<double>(wheel.deltaY * pixels_per_wheel_unit));
        return;
    }
    const float delta = wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY;
    shared_.set_x(layout::clamp_scroll(
        shared_.x() + static_cast<int>(std::lround(-delta * pixels_per_wheel_unit)),
        columns_.content_width(), view_width()));
}

void MixerView::timerCallback()
{
    sync_strips();
    // The meters move by the time that has really passed, whatever the timer's
    // rate turns out to be.
    const double now = juce::Time::getMillisecondCounterHiRes();
    const double since = last_poll_ms_ > 0.0 ? (now - last_poll_ms_) / 1000.0
                                             : 1.0 / refreshes_per_second;
    model_.poll_meters(since);
    inputs_.update(since);
    last_poll_ms_ = now;
    show_state();
}

void MixerView::show_state()
{
    bool sends_changed = false;
    bool tagged = false; // or no longer: the control beside it has another width
    StripContent content;
    content.cue = model_.can_cue();
    std::vector<juce::String> send_names;
    const std::vector<MixerModel::StripView> views = model_.strips();
    for (std::size_t n = 0; n < strips_.size(); ++n) {
        const auto position = model_.track_position(ids_[n]);
        if (!position) {
            continue; // deleted since the last refresh
        }
        const MixerModel::StripView& view = views.at(*position);
        Strip& strip = *strips_[n];
        const auto name = utf8(view.name);
        name_controls(strip, name);
        const ControlModulation pan = view.pan_modulation.in_units(
            [](double at) { return MixerModel::control_from_pan(at); });
        strip.pan.follow(pan.shown(MixerModel::control_from_pan(view.pan)));
        show_output(strip, view.output);
        show_input(strip, view.input);
        show_delay(strip, view.delay);
        show_sides(strip, view);
        if (freezing_ != nullptr) {
            strip.frozen.show(utf8(view.name), freezing_->state(ids_[n]));
        }
        content.input = content.input || view.input;
        content.tap = content.tap || (view.input && view.input->chosen.is_chosen());
        // MOD-6: the mark, and the value moving.
        const bool mapping = modulation_.mapping();
        tagged |= strip.show(view, model_.track_meter(*position), inputs_.view(ids_[n]), mapping);
        tagged |= strip.pan_modulation.show(
            strip.pan, pan, [&strip](double at) { return strip.pan.getTextFromValue(at); },
            mapping);
        sends_changed |= sync_sends(strip, ids_[n], view.sends);
        for (std::size_t send = 0; send < view.sends.size(); ++send) {
            tagged |= show_send(*strip.sends[send], view.sends[send], name);
        }
        if (send_names.empty()) {
            for (const MixerModel::SendView& send : view.sends) {
                send_names.push_back(utf8(send.name));
            }
        }
        content.sends = view.sends.size();
        const auto macros = modulation_.strip_macros(ids_[n]);
        sends_changed |= sync_macros(strip, macros);
        for (std::size_t macro = 0; macro < macros.size(); ++macro) {
            tagged |= show_macro(*strip.macros[macro], macros[macro], name);
        }
        content.macros = std::max(content.macros, macros.size());
    }
    if (send_names != send_names_) {
        send_names_ = std::move(send_names);
        names_->repaint();
    }
    if (sends_changed || content != content_) {
        content_ = content;
        rows_changed();
    } else if (tagged) {
        resized();
    }
    if (main_->show_volume(model_.main_volume_db(), model_.main_volume_modulation(),
                           modulation_.mapping())) {
        layout_main();
    }
    main_->meter.show(model_.main_meter());
}

} // namespace evenflow::app
