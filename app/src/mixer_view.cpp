// SPDX-License-Identifier: AGPL-3.0-or-later

#include "mixer_view.hpp"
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
constexpr int row_height = 26;
constexpr int row_gap = 3;
constexpr int name_height = 20;
constexpr int text_box_width = 64;
constexpr int pan_value_width = 46;
constexpr int meter_height = 22;
constexpr int send_name_height = 18;
constexpr int send_level_height = 22;
constexpr int send_gap = 5;
constexpr int send_height = send_gap + send_name_height + send_level_height;
constexpr int pre_width = 38;
constexpr int monitor_width = 44;
constexpr int output_height = row_gap + row_height;

constexpr const char* no_input = "No input";

juce::String default_output(const MixerModel::OutputView& view)
{
    return view.group.empty() ? juce::String("Main") : utf8(view.group);
}

void cover(juce::TextButton& map)
{
    map.setColour(juce::TextButton::buttonColourId, parts::to_juce(look::source_colour(look::Source::note)));
    map.setMouseClickGrabsKeyboardFocus(false);
}

} // namespace

class MixerView::Frames final : public juce::Component {
public:
    explicit Frames(MixerView& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override
    {
        const auto& model = owner_.model_;
        for (std::size_t n = 0; n < owner_.strips_.size(); ++n) {
            const Strip& strip = *owner_.strips_[n];
            if (strip.home != this || !strip.frame.intersects(g.getClipBounds())) {
                continue;
            }
            g.setColour(parts::to_juce(look::panel));
            g.fillRect(strip.frame);
            // A track deleted since the last refresh still has its strip.
            const auto position = model.track_position(owner_.ids_[n]);
            if (!position) {
                continue;
            }
            if (const auto colour = model.strip(*position).colour) {
                g.setColour(juce::Colour(colour->red, colour->green, colour->blue));
                g.fillRect(strip.frame.withHeight(2));
            }
        }
    }

private:
    MixerView& owner_;
};

MixerView::Strip::Strip()
    : volume(MixerModel::volume_control()), pan(MixerModel::pan_control()),
      delay(MixerModel::delay_control(engine::TrackDelay::Unit::ms, engine::TrackDelay::max_ms))
{
    delay.setSliderStyle(juce::Slider::LinearHorizontal);
    delay.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    delay.setTooltip("How much later this track is heard, or earlier below 0 "
                     "(double-click for none)");
    delay.setScrollWheelEnabled(false);
    // A new delay compiles the Project again: once, as the drag ends.
    delay.setChangeNotificationOnlyOnRelease(true);
    delay_unit.setTooltip("The unit of the delay: ms or samples. Click for the other");
    delay_unit.setMouseClickGrabsKeyboardFocus(false);
    volume.setSliderStyle(juce::Slider::LinearHorizontal);
    volume.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    volume.setTooltip("Volume (double-click to reset to 0 dB)");
    pan.setSliderStyle(juce::Slider::LinearHorizontal);
    pan.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    pan.setTooltip("Pan: negative is left, positive is right (double-click to centre)");
    // The wheel scrolls the strips, and these come under the pointer as it does.
    volume.setScrollWheelEnabled(false);
    pan.setScrollWheelEnabled(false);
    mute.setTooltip("Silences this track");
    // Space plays and stops the Transport even after a click on these.
    mute.setMouseClickGrabsKeyboardFocus(false);
    solo.setMouseClickGrabsKeyboardFocus(false);
    output.setTooltip("Where this track's audio goes");
    output.setMouseClickGrabsKeyboardFocus(false);
    input.setTooltip("The track whose audio this one takes in");
    input.setMouseClickGrabsKeyboardFocus(false);
    tap.setTooltip("Where the audio is taken from that track");
    tap.setMouseClickGrabsKeyboardFocus(false);
    tap.offer(tap_names(), 1);
    monitor.setTooltip("Whether what this track takes in is heard");
    monitor.setMouseClickGrabsKeyboardFocus(false);
    name.setJustificationType(juce::Justification::centred);
    pan_modulation.now.setJustificationType(juce::Justification::centredLeft);
    volume_modulation.map.setTooltip("Modulates this volume with the Source picked");
    pan_modulation.map.setTooltip("Modulates this pan with the Source picked");
    map_mute.setTooltip("Modulates this mute with the Source picked");
    cover(map_mute);
}

MixerView::SendRow::SendRow(engine::TrackId to_return)
    : to(to_return), level(MixerModel::send_control())
{
    name.setFont(parts::font(look::smallest_text));
    name.setMinimumHorizontalScale(0.8f);
    modulated.now.setFont(parts::font(look::smallest_text));
    pre.setTooltip("Post: the Send takes what the volume and pan let through. "
                   "Pre: it takes what the chain gives, whatever they are");
    pre.setMouseClickGrabsKeyboardFocus(false);
    level.setSliderStyle(juce::Slider::LinearHorizontal);
    level.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, send_level_height);
    level.setTooltip("How much goes to this Return (double-click for nothing)");
    level.setScrollWheelEnabled(false);
    modulated.map.setTooltip("Modulates this Send with the Source picked");
}

MixerView::MixerView(MixerModel& model, GridModel& grid, ModulationModel& modulation,
                     SharedScroll& scroll)
    : model_(model), grid_(grid), modulation_(modulation), shared_(scroll)
{
    content_ = std::make_unique<Frames>(*this);
    returns_content_ = std::make_unique<Frames>(*this);
    clip_.addAndMakeVisible(*content_);
    returns_clip_.addAndMakeVisible(*returns_content_);
    addAndMakeVisible(clip_);
    addAndMakeVisible(returns_clip_);

    main_ = std::make_unique<Strip>();
    main_->volume.setTooltip("Main volume (double-click to reset to 0 dB)");
    name_controls(*main_, "Main");
    main_->volume.onValueChange = [this] {
        model_.set_main_volume_db(MixerModel::volume_from_control(main_->volume.getValue()),
                                  main_->volume.gesture());
    };
    main_->meter.on_clear_clip = [this] { model_.reset_main_clip(); };
    select_main_.setTooltip("Shows the effects on Main");
    select_main_.setMouseClickGrabsKeyboardFocus(false);
    select_main_.addMouseListener(this, false); // for its menu
    select_main_.onClick = [this] {
        grid_.select_main();
        show_state();
    };
    addAndMakeVisible(select_main_);
    addAndMakeVisible(main_->meter);
    addAndMakeVisible(main_->volume);
    make_row_button(show_inputs_, "Shows what each Audio Track takes in");
    make_row_button(show_outputs_, "Shows where each strip's audio goes");
    make_row_button(show_sends_, "Shows the strips' Sends to the Returns");
    make_row_button(show_delays_, "Shows each track's delay");
    show_delays_.setToggleState(false, juce::dontSendNotification);
    make_row_button(show_macros_, "Shows the mapped Macros of the first Stack in each track's chain");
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

void MixerView::make_row_button(juce::TextButton& button, const juce::String& tip)
{
    button.setTooltip(tip);
    button.setMouseClickGrabsKeyboardFocus(false);
    button.setToggleState(true, juce::dontSendNotification);
    button.onClick = [this, &button] {
        button.setToggleState(!button.getToggleState(), juce::dontSendNotification);
        show_state();
        height_changed();
    };
    addAndMakeVisible(button);
}

std::array<std::pair<std::string, juce::TextButton*>, 5> MixerView::row_buttons()
{
    return {{{"inputs", &show_inputs_},
             {"outputs", &show_outputs_},
             {"sends", &show_sends_},
             {"delays", &show_delays_},
             {"macros", &show_macros_}}};
}

std::set<std::string> MixerView::hidden_rows() const
{
    std::set<std::string> hidden;
    for (const auto& [name, button] : const_cast<MixerView*>(this)->row_buttons()) {
        if (!button->getToggleState()) {
            hidden.insert(name);
        }
    }
    return hidden;
}

void MixerView::hide_rows(const std::set<std::string>& hidden)
{
    for (const auto& [name, button] : row_buttons()) {
        button->setToggleState(!hidden.contains(name), juce::dontSendNotification);
    }
    show_state();
    height_changed();
}

int MixerView::wanted_height() const
{
    return min_height
           + (show_inputs_.getToggleState() ? (any_tap_ ? 2 : 1) * output_height : 0)
           + (show_outputs_.getToggleState() ? output_height : 0)
           + (show_sends_.getToggleState() ? static_cast<int>(returns_) * send_height : 0)
           + (show_delays_.getToggleState() ? output_height : 0)
           + (show_macros_.getToggleState() ? static_cast<int>(macros_) * send_height : 0);
}

void MixerView::height_changed()
{
    if (on_height_changed) {
        on_height_changed();
    }
    resized(); // also where the window gives it the height it had
    content_->repaint();
    returns_content_->repaint();
}

int MixerView::view_width() const
{
    return plan_.tracks_width + 2 * layout::track_gap;
}

void MixerView::name_controls(Strip& strip, const juce::String& track)
{
    // The strips stand side by side with the same controls: what a screen
    // reader says of one must name its track.
    strip.name.setTitle(track + " name");
    strip.meter.setTitle(track + " level");
    strip.volume.setTitle(track + " volume");
    strip.pan.setTitle(track + " pan");
    strip.mute.setTitle(track + " mute");
    strip.solo.setTitle(track + " solo");
    strip.output.setTitle(track + " output");
    strip.input.setTitle(track + " input");
    strip.tap.setTitle(track + " input tap point");
    strip.monitor.setTitle(track + " input monitor");
    strip.delay.setTitle(track + " delay");
    strip.delay_unit.setTitle(track + " delay unit");
    strip.volume_modulation.now.setTitle(track + " volume now");
    strip.pan_modulation.now.setTitle(track + " pan now");
    strip.volume_modulation.map.setTitle("Map " + track + " volume");
    strip.pan_modulation.map.setTitle("Map " + track + " pan");
    strip.map_mute.setTitle("Map " + track + " mute");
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
            if (input.output) {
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
    s.monitor.onClick = [this, position, &s] {
        if (const auto at = position()) {
            model_.set_input_monitor(*at, !s.monitor.getToggleState());
            show_state();
        }
    };
    s.home->addChildComponent(s.input);
    s.home->addChildComponent(s.tap);
    s.home->addChildComponent(s.monitor);
    s.home->addChildComponent(s.output);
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
    s.home->addChildComponent(s.delay);
    s.home->addChildComponent(s.delay_unit);
}

void MixerView::show_delay(Strip& strip, const engine::TrackDelay& delay)
{
    const bool shown = show_delays_.getToggleState();
    strip.delay.setVisible(shown);
    strip.delay_unit.setVisible(shown);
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
    s.volume.onValueChange = [this, position, &s] {
        if (const auto at = position()) {
            say(model_.set_volume_db(*at, MixerModel::volume_from_control(s.volume.getValue()),
                                     s.volume.gesture()));
        }
    };
    s.pan.onValueChange = [this, position, &s] {
        if (const auto at = position()) {
            say(model_.set_pan(*at, MixerModel::pan_from_control(s.pan.getValue()),
                               s.pan.gesture()));
        }
    };
    s.mute.onClick = [this, position] {
        if (const auto at = position()) {
            say(model_.set_mute(*at, !model_.strip(*at).mute));
        }
    };
    s.solo.onClick = [this, position] {
        if (const auto at = position()) {
            const auto held = juce::ModifierKeys::currentModifiers;
            if (held.isCommandDown() && model_.strip(*at).solo_safe) {
                model_.toggle_solo_safe(*at);
            } else {
                model_.toggle_solo(*at, held.isShiftDown());
            }
            sync_strips();
            show_state(); // the others' Solo buttons follow at once
        }
    };
    make_routing(s, track);
    make_delay(s, track);
    s.meter.on_clear_clip = [this, position] {
        if (const auto at = position()) {
            model_.reset_clip(*at);
        }
    };
    s.volume_modulation.map.onClick = [this, track] { told(modulation_.click_track_volume(track)); };
    s.pan_modulation.map.onClick = [this, track] { told(modulation_.click_track_pan(track)); };
    s.map_mute.onClick = [this, track] { told(modulation_.click_track_mute(track)); };
    s.home->addAndMakeVisible(s.name);
    s.home->addAndMakeVisible(s.meter);
    s.home->addAndMakeVisible(s.volume);
    s.home->addAndMakeVisible(s.pan);
    s.home->addAndMakeVisible(s.mute);
    s.home->addAndMakeVisible(s.solo);
    s.home->addChildComponent(s.volume_modulation.now);
    s.home->addChildComponent(s.pan_modulation.now);
    s.home->addChildComponent(s.volume_modulation.map);
    s.home->addChildComponent(s.pan_modulation.map);
    s.home->addChildComponent(s.map_mute);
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
    home.addChildComponent(row.name);
    home.addChildComponent(row.modulated.now);
    home.addChildComponent(row.pre);
    home.addChildComponent(row.level);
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
        make_send(*rows.back(), track, *strip.home);
    }
    strip.sends = std::move(rows);
    return true;
}

void MixerView::show_send(SendRow& row, const MixerModel::SendView& view,
                          const juce::String& track)
{
    const auto to = juce::String::fromUTF8(view.name.c_str());
    const juce::String title = track + " send to " + to;
    row.name.setText(to, juce::dontSendNotification);
    row.name.setTitle(title + " name");
    row.level.setTitle(title);
    row.modulated.now.setTitle(title + " now");
    row.pre.setTitle(title + " pre-fader");
    row.modulated.map.setTitle("Map " + title);

    const bool shown = show_sends_.getToggleState();
    row.name.setVisible(shown);
    row.pre.setVisible(shown);
    row.level.setVisible(shown);
    row.pre.setToggleState(view.pre_fader, juce::dontSendNotification);
    row.pre.setButtonText(view.pre_fader ? "Pre" : "Post");
    row.level.setValue(MixerModel::control_from_volume(view.level_db),
                       juce::dontSendNotification);
    row.modulated.show(
        row.level, view.modulation,
        [&row](double level_db) {
            return row.level.getTextFromValue(MixerModel::control_from_volume(level_db));
        },
        shown && modulation_.mapping());
    if (!shown) {
        row.modulated.now.setVisible(false);
    }
}

MixerView::MacroRow::MacroRow(engine::MacroId of)
    : macro(of), value(ModulationModel::macro_control())
{
    name.setFont(parts::font(look::smallest_text));
    name.setMinimumHorizontalScale(0.8f);
    modulated.now.setFont(parts::font(look::smallest_text));
    value.setSliderStyle(juce::Slider::LinearHorizontal);
    value.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, send_level_height);
    value.setTooltip("A Macro of the first Stack in this track's chain (double-click to reset)");
    value.setScrollWheelEnabled(false);
    modulated.map.setTooltip("Modulates this Macro with the Source picked");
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
        strip.home->addChildComponent(row.name);
        strip.home->addChildComponent(row.modulated.now);
        strip.home->addChildComponent(row.value);
        strip.home->addChildComponent(row.modulated.map);
    }
    strip.macros = std::move(rows);
    return true;
}

void MixerView::show_macro(MacroRow& row, const ModulationModel::MacroView& view,
                           const juce::String& track)
{
    const juce::String title = track + " Macro " + utf8(view.name);
    row.name.setText(utf8(view.name), juce::dontSendNotification);
    row.name.setColour(juce::Label::textColourId,
                       view.colour ? juce::Colour(view.colour->red, view.colour->green,
                                                  view.colour->blue)
                                   : findColour(juce::Label::textColourId));
    row.name.setTitle(title + " name");
    row.value.setTitle(title);
    row.modulated.now.setTitle(title + " now");
    row.modulated.map.setTitle("Map " + title);
    const bool shown = show_macros_.getToggleState();
    row.name.setVisible(shown);
    row.value.setVisible(shown);
    if (row.default_value != view.default_value) {
        row.default_value = view.default_value;
        row.value.set_spec(ModulationModel::macro_control(view.default_value));
    }
    row.value.follow(view.value);
    row.modulated.show(
        row.value, view.modulation,
        [&row](double value) { return row.value.getTextFromValue(100.0 * value); },
        shown && modulation_.mapping());
    if (!shown) {
        row.modulated.now.setVisible(false);
    }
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
        strip->home = strip->is_return ? returns_content_.get() : content_.get();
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
    content_->repaint();
    returns_content_->repaint();
}

void MixerView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    g.setColour(parts::to_juce(look::panel));
    g.fillRect(main_frame());
    g.setColour(parts::to_juce(look::line));
    g.fillRect(plan_.pinned_x - 7, 0, 1, getHeight());
}

juce::Rectangle<int> MixerView::main_frame() const
{
    return {plan_.pinned_column_x(plan_.returns_seen), 2, plan_.pinned_column, getHeight() - 4};
}

void MixerView::layout(Strip& strip, int x, int width)
{
    strip.frame = {x, 2, width, content_->getHeight() - 4};
    auto area = strip.frame.reduced(4, 2);
    auto name = area.removeFromTop(name_height);
    strip.volume_modulation.now.setBounds(name.removeFromRight(text_box_width));
    strip.name.setBounds(name);
    strip.meter.setBounds(area.removeFromTop(meter_height));
    area.removeFromTop(row_gap);
    strip.volume.setBounds(area.removeFromTop(row_height));
    strip.volume_modulation.map.setBounds(strip.volume.getBounds());
    area.removeFromTop(row_gap);
    strip.pan_modulation.map.setBounds(area.removeFromTop(row_height));
    layout_pan(strip);
    area.removeFromTop(row_gap);
    auto buttons = area.removeFromTop(row_height);
    strip.mute.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2 - 2));
    strip.map_mute.setBounds(strip.mute.getBounds());
    buttons.removeFromLeft(4);
    strip.solo.setBounds(buttons);
    if (show_inputs_.getToggleState()) {
        area.removeFromTop(row_gap);
        auto row = area.removeFromTop(row_height);
        strip.monitor.setBounds(row.removeFromRight(monitor_width));
        row.removeFromRight(4);
        strip.input.setBounds(row);
        if (any_tap_) {
            area.removeFromTop(row_gap);
            strip.tap.setBounds(area.removeFromTop(row_height));
        }
    }
    if (show_outputs_.getToggleState()) {
        area.removeFromTop(row_gap);
        strip.output.setBounds(area.removeFromTop(row_height));
    }
    if (show_delays_.getToggleState()) {
        area.removeFromTop(row_gap);
        auto row = area.removeFromTop(row_height);
        strip.delay_unit.setBounds(row.removeFromRight(monitor_width));
        row.removeFromRight(4);
        strip.delay.setBounds(row);
    }
    const int sends_top = area.getY();
    for (const auto& send : strip.sends) {
        area.removeFromTop(send_gap);
        auto title = area.removeFromTop(send_name_height);
        send->pre.setBounds(title.removeFromRight(pre_width));
        send->modulated.now.setBounds(title.removeFromRight(text_box_width));
        send->name.setBounds(title);
        send->level.setBounds(area.removeFromTop(send_level_height));
        send->modulated.map.setBounds(send->level.getBounds());
    }
    if (!show_sends_.getToggleState()) {
        area = area.withTop(sends_top);
    }
    for (const auto& macro : strip.macros) {
        area.removeFromTop(send_gap);
        auto title = area.removeFromTop(send_name_height);
        macro->modulated.now.setBounds(title.removeFromRight(text_box_width));
        macro->name.setBounds(title);
        macro->value.setBounds(area.removeFromTop(send_level_height));
        macro->modulated.map.setBounds(macro->value.getBounds());
    }
}

void MixerView::layout_pan(Strip& strip)
{
    auto row = strip.pan_modulation.map.getBounds();
    if (strip.pan_modulation.now.isVisible()) {
        strip.pan_modulation.now.setBounds(row.removeFromLeft(pan_value_width));
    }
    strip.pan.setBounds(row);
}

void MixerView::show_mute(Strip& strip, const MixerModel::StripView& view)
{
    strip.mute.setToggleState(view.mute, juce::dontSendNotification);
    const ControlModulation& modulation = view.mute_modulation;
    strip.mute.setEnabled(!modulation.driven);
    const bool muted = modulation.now ? *modulation.now >= 0.5 : view.mute;
    strip.mute.setButtonText(!modulation.any() ? "Mute" : muted ? "Muted" : "Unmuted");
    const auto tint = modulation.driven      ? parts::to_juce(look::well)
                      : modulation.modulated ? parts::to_juce(look::mix(look::field, look::meter, 0.4))
                                             : strip.mute.getLookAndFeel().findColour(
                                                   juce::TextButton::buttonColourId);
    strip.mute.setColour(juce::TextButton::buttonColourId, tint);
}

void MixerView::show_solo(Strip& strip, const MixerModel::StripView& view)
{
    strip.solo.setToggleState(view.solo, juce::dontSendNotification);
    strip.solo.setButtonText(view.solo_safe.value_or(false) ? "Solo safe" : "Solo");
    const juce::String tip = "Plays only this track; Shift-click adds to the tracks soloed";
    strip.solo.setTooltip(
        view.solo_safe ? tip + ". Ctrl-click (Cmd on a Mac) keeps this Return heard whatever is "
                               "soloed"
                       : tip);
}

void MixerView::show_output(Strip& strip, const MixerModel::OutputView& view)
{
    using Kind = engine::AudioOutput::Kind;
    strip.output.setVisible(show_outputs_.getToggleState());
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
    const bool shown = view && show_inputs_.getToggleState();
    strip.input.setVisible(shown);
    strip.monitor.setVisible(shown);
    strip.has_tap = view && view->chosen.track && !view->chosen.output;
    strip.tap.setVisible(shown && strip.has_tap);
    if (!view) {
        return;
    }
    strip.input.show_text(view->chosen.track ? utf8(view->from) : juce::String(no_input));
    strip.monitor.setToggleState(view->chosen.monitor, juce::dontSendNotification);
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
    for (const TrackChoice& from : model_.input_tracks(track)) {
        items.add(with_loop(utf8(from.name), from.loop));
        inputs.push_back({.track = from.id, .output = from.output});
        if (!from.loop.empty()) {
            barred.push_back(items.size());
        }
    }
    const auto chosen = std::ranges::find_if(inputs, [&view](const engine::AudioInput& input) {
        return input.track == view->chosen.track && input.output == view->chosen.output;
    });
    if (strip.input.offer(items, static_cast<int>(chosen - inputs.begin()) + 1, barred)) {
        strip.inputs = std::move(inputs);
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
    plan_ = layout::grid_plan(getWidth(), returns, layout::column_for_now);
    columns_ = layout::TrackColumns(groups, plan_);

    const int height = std::max(wanted_height(), getHeight());
    clip_.setBounds(plan_.tracks_x - layout::track_gap, 0, view_width(), getHeight());
    content_->setSize(columns_.content_width(), height);
    const int pitch = plan_.pinned_column + layout::track_gap;
    returns_clip_.setBounds(plan_.pinned_column_x(0), 0,
                            static_cast<int>(plan_.returns_seen) * pitch, getHeight());
    returns_content_->setSize(static_cast<int>(returns) * pitch, height);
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
    // Main's, which does not scroll.
    auto main = main_frame().reduced(4, 2);
    select_main_.setBounds(main.removeFromTop(name_height));
    main_->meter.setBounds(main.removeFromTop(meter_height));
    main.removeFromTop(row_gap);
    main_->volume.setBounds(main.removeFromTop(row_height));
    // What shows and hides the rows stands under the Scenes.
    auto side = juce::Rectangle<int>(plan_.scenes_x, 4, plan_.scenes_width, getHeight() - 8);
    for (const auto& [left, right] :
         {std::pair{&show_inputs_, &show_outputs_}, {&show_sends_, &show_delays_},
          {&show_macros_, static_cast<juce::TextButton*>(nullptr)}}) {
        auto row = side.removeFromTop(row_height);
        side.removeFromTop(row_gap);
        left->setBounds(row.removeFromLeft(row.getWidth() / 2 - 2));
        if (right != nullptr) {
            right->setBounds(row.withTrimmedLeft(4));
        }
    }
    vbar_.setBounds(plan_.bar_x - 1, 0, layout::scrollbar_width, getHeight());
    vbar_.setRangeLimits(0.0, height);
    scroll_y_ = layout::clamp_scroll(scroll_y_, height, getHeight());
    vbar_.setCurrentRange(scroll_y_, getHeight(), juce::dontSendNotification);
    vbar_.setVisible(height > getHeight());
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
    content_->setTopLeftPosition(-shared_.x(), -scroll_y_);
    returns_content_->setTopLeftPosition(
        -static_cast<int>(shared_.first_return()) * (plan_.pinned_column + layout::track_gap),
        -scroll_y_);
}

void MixerView::scrollBarMoved(juce::ScrollBar*, double new_start)
{
    scroll_y_ = layout::clamp_scroll(static_cast<int>(std::lround(new_start)),
                                     content_->getHeight(), getHeight());
    apply_scroll();
}

void MixerView::scroll_moved()
{
    // A track just added may be what is scrolled to: without its strip, the
    // strips would be too narrow and would hold the scroll short of it.
    sync_strips();
    apply_scroll();
}

void MixerView::mouseDown(const juce::MouseEvent& event)
{
    if (event.eventComponent != &select_main_ || !event.mods.isPopupMenu()) {
        return;
    }
    grid_.select_main();
    show_state();
    juce::PopupMenu menu;
    menu.addItem("Clear sound", [self = juce::Component::SafePointer<MixerView>(this)] {
        if (self != nullptr) {
            self->grid_.clear_sound_of_selection();
        }
    });
    menu.showMenuAsync(
        juce::PopupMenu::Options().withTargetComponent(select_main_).withMousePosition());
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
    model_.poll_meters(last_poll_ms_ > 0.0 ? (now - last_poll_ms_) / 1000.0
                                           : 1.0 / refreshes_per_second);
    last_poll_ms_ = now;
    show_state();
}

void MixerView::show_state()
{
    bool sends_changed = false;
    bool any_tap = false;
    std::size_t returns = 0;
    std::size_t most_macros = 0;
    for (std::size_t n = 0; n < strips_.size(); ++n) {
        const auto position = model_.track_position(ids_[n]);
        if (!position) {
            continue; // deleted since the last refresh
        }
        const auto view = model_.strip(*position);
        Strip& strip = *strips_[n];
        strip.meter.show(model_.track_meter(*position));
        const auto name = juce::String::fromUTF8(view.name.c_str());
        strip.name.setText(name, juce::dontSendNotification);
        name_controls(strip, name);
        strip.volume.setValue(MixerModel::control_from_volume(view.volume_db),
                              juce::dontSendNotification);
        strip.pan.setValue(MixerModel::control_from_pan(view.pan), juce::dontSendNotification);
        show_mute(strip, view);
        show_solo(strip, view);
        show_output(strip, view.output);
        show_input(strip, view.input);
        show_delay(strip, view.delay);
        any_tap = any_tap || strip.has_tap;
        // MOD-6: the mark, and the value moving.
        const bool mapping = modulation_.mapping();
        strip.volume_modulation.show(
            strip.volume, view.volume_modulation,
            [&strip](double volume_db) {
                return strip.volume.getTextFromValue(MixerModel::control_from_volume(volume_db));
            },
            mapping);
        if (strip.pan_modulation.show(
                strip.pan, view.pan_modulation,
                [&strip](double pan) {
                    return strip.pan.getTextFromValue(MixerModel::control_from_pan(pan));
                },
                mapping)) {
            layout_pan(strip);
        }
        strip.map_mute.setVisible(mapping);
        sends_changed |= sync_sends(strip, ids_[n], view.sends);
        for (std::size_t send = 0; send < view.sends.size(); ++send) {
            show_send(*strip.sends[send], view.sends[send], name);
        }
        returns = view.sends.size();
        const auto macros = modulation_.strip_macros(ids_[n]);
        sends_changed |= sync_macros(strip, macros);
        for (std::size_t macro = 0; macro < macros.size(); ++macro) {
            show_macro(*strip.macros[macro], macros[macro], name);
        }
        most_macros = std::max(most_macros, macros.size());
    }
    show_macros_.setEnabled(most_macros > 0);
    show_sends_.setEnabled(returns > 0);
    if (sends_changed || returns != returns_ || any_tap != any_tap_ || most_macros != macros_) {
        macros_ = most_macros;
        returns_ = returns;
        any_tap_ = any_tap;
        height_changed();
    }
    select_main_.setToggleState(grid_.selection().kind == GridModel::Selection::Kind::main,
                                juce::dontSendNotification);
    main_->volume.setValue(MixerModel::control_from_volume(model_.main_volume_db()),
                           juce::dontSendNotification);
    main_->meter.show(model_.main_meter());
}

} // namespace evenflow::app
