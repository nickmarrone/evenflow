// SPDX-License-Identifier: AGPL-3.0-or-later

#include "transport_bar.hpp"
#include "parts.hpp"
#include "tempo_controls.hpp"
#include "track_text.hpp"
#include <evenflow/app/look.hpp>

#include <evenflow/app/status_text.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <tuple>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 30;

// The menus' names have this much room (AppLookAndFeel).
constexpr float menu_name_room = 18.0F;
constexpr float large_number = 24.0F; // points, for the position and the tempo

} // namespace

TransportBar::TransportBar(engine::Engine& engine, ProjectSession& session, GridModel& grid,
                           juce::MenuBarModel& menu)
    : engine_(engine), session_(session), project_(session.project()), grid_(grid),
      transport_(engine.transport()), menus_(&menu),
      tempo_(tempo_control()),
      numerator_(beats_control()),
      metronome_volume_({.min = 0.0,
                         .max = 100.0,
                         .default_value = engine::Metronome::default_volume * 100.0,
                         .unit = "%",
                         .decimals = 0}),
      cable_opacity_({.min = 0.0, .max = 100.0, .default_value = 60.0, .unit = "%", .decimals = 0})
{
    record_.onClick = [this] {
        session_.recorder().toggle();
        show_state();
    };
    addAndMakeVisible(record_);
    record_menu_.setTooltip("How Record records, and Disarm all");
    record_menu_.onClick = [this] {
        if (on_record_menu) {
            on_record_menu();
        }
    };
    addAndMakeVisible(record_menu_);
    keep_.onClick = [this] { session_.kept().keep(); };
    addChildComponent(keep_);
    play_.onClick = [this] { (void)transport_.play(); };
    // Stop while stopped returns to the start (TR-2).
    stop_.onClick = [this] { (void)transport_.stop(); };
    addAndMakeVisible(play_);
    addAndMakeVisible(stop_);
    stop_all_sound_.setTooltip("Silences everything at once: clips, notes, effects and plugins");
    stop_all_sound_.onClick = [this] { grid_.stop_all_sound(); };
    addAndMakeVisible(stop_all_sound_);

    // The figures of the typeface all have one width.
    position_.setFont(parts::font(large_number, parts::Weight::bold));
    position_.setJustificationType(juce::Justification::centredLeft);
    position_.setBorderSize({0, 0, 0, 0});
    position_.setTooltip("Position: bar.beat.sixteenth (double-click to type where to go)");
    position_.onTextChange = [this] {
        auto to = position_from_text(position_.getText().toStdString(),
                                           transport_.state().meter);
        // Of the bars that the song has there.
        const engine::TempoMap& song = project_.tempo_map();
        if (!transport_.state().time_signature_held && song.changes_signature()) {
            for (const engine::SignatureChange& change : song.signatures()) {
                const auto there = position_from_text(position_.getText().toStdString(),
                                                      song.meter_at(change.tick));
                if (there && *there >= change.tick) {
                    to = there;
                }
            }
        }
        if (to) {
            (void)transport_.locate(*to);
        }
        show_state();
    };
    position_.setTitle("Position");
    addAndMakeVisible(position_);

    addAndMakeVisible(menus_);
    for (juce::Label* const caption : {&sync_caption_, &signature_caption_, &quantization_caption_,
                                       &metronome_caption_, &next_actions_caption_,
                                       &cables_caption_}) {
        caption->setFont(parts::font(look::smallest_text));
        caption->setColour(juce::Label::textColourId, parts::to_juce(look::muted));
        caption->setBorderSize({0, 0, 0, 0});
        addAndMakeVisible(*caption);
    }

    // 20 to 999 BPM in steps of 0.01 (TR-4): a click types a value, a drag up or down and
    // the wheel change it.
    tempo_.setSliderStyle(juce::Slider::LinearBarVertical);
    tempo_.set_text_points(large_number);
    tempo_.set_wheel_step(1.0);
    tempo_.setRange(engine::Tempo::min_hundredths_of_bpm / 100.0,
                    engine::Tempo::max_hundredths_of_bpm / 100.0, 0.01);
    // The Project keeps the tempo, to save it; the Transport plays it.
    tempo_.setValue(project_.tempo().bpm(), juce::dontSendNotification);
    tempo_.onValueChange = [this] {
        // The Project keeps it, the Transport plays it at once; one drag is
        // one undo step.
        session_.set_tempo(engine::Tempo::from_bpm(tempo_.getValue()), tempo_.gesture());
    };
    tempo_.setTitle("Tempo");
    addAndMakeVisible(tempo_);
    clock_.setTitle("Tempo source");
    clock_.setFont(parts::font(look::smallest_text));
    clock_.setBorderSize({0, 0, 0, 0});
    clock_.setInterceptsMouseClicks(false, false);
    addChildComponent(clock_);
    for (const auto& [button, title, of] :
         {std::tuple{&release_tempo_, "Release tempo", "tempo"},
          {&release_signature_, "Release time signature", "time signature"}}) {
        button->setTitle(title);
        button->setTooltip(juce::String("Set by hand or by a Scene; click for the ") + of
                           + " that the Timeline has here");
        button->setToggleState(true, juce::dontSendNotification); // bright, as it is news
        addChildComponent(*button);
    }
    release_tempo_.onClick = [this] { engine_.transport().release_tempo(); };
    release_signature_.onClick = [this] { engine_.transport().release_time_signature(); };

    sync_button_.setTitle("Tempo sync");
    sync_button_.onClick = [this] {
        if (sync_ != nullptr && sync_->show_window) {
            sync_->show_window();
        }
    };
    addAndMakeVisible(sync_button_);

    // Time signature (TR-5): 1 to 99 over 1, 2, 4, 8 or 16.
    numerator_.setSliderStyle(juce::Slider::LinearBarVertical);
    numerator_.set_wheel_step(1.0);
    numerator_.setRange(engine::TimeSignature::min_numerator, engine::TimeSignature::max_numerator,
                        1.0);
    numerator_.setValue(project_.time_signature().numerator, juce::dontSendNotification);
    numerator_.onValueChange = [this] { change_time_signature(); };
    numerator_.setTitle("Beats in a bar");
    addAndMakeVisible(numerator_);
    over_.setText("/", juce::dontSendNotification);
    over_.setJustificationType(juce::Justification::centred);
    over_.setBorderSize({0, 0, 0, 0});
    addAndMakeVisible(over_);
    for (const int denominator : {1, 2, 4, 8, 16}) {
        denominator_.addItem(juce::String(denominator), denominator);
    }
    denominator_.follow(project_.time_signature().denominator);
    denominator_.on_choice = [this] { change_time_signature(); };
    denominator_.setTitle("Beat length");
    addAndMakeVisible(denominator_);

    // Metronome (TR-7): on or off, and its own volume.
    metronome_.show(engine_.metronome().enabled());
    metronome_.onClick = [this] { engine_.metronome().set_enabled(metronome_.getToggleState()); };
    addAndMakeVisible(metronome_);
    metronome_volume_.setSliderStyle(juce::Slider::LinearHorizontal);
    metronome_volume_.setRange(0.0, 100.0, 1.0);
    metronome_volume_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 42, 24);
    metronome_volume_.setValue(engine_.metronome().volume() * 100.0, juce::dontSendNotification);
    metronome_volume_.setTooltip("Metronome volume");
    metronome_volume_.onValueChange = [this] {
        engine_.metronome().set_volume(metronome_volume_.getValue() / 100.0);
    };
    metronome_volume_.setTitle("Metronome volume");
    addAndMakeVisible(metronome_volume_);

    // The global launch quantization (TR-10); clips follow it unless given
    // their own (TR-11).
    quantizations_ = launch_quantization_choices();
    for (std::size_t i = 0; i < quantizations_.size(); ++i) {
        const std::string name = launch_quantization_name(quantizations_[i]);
        // ComboBox ids start at 1.
        quantization_.addItem(utf8(name), static_cast<int>(i) + 1);
    }
    quantization_.setTooltip("Global launch quantization");
    quantization_.on_choice = [this] {
        const int id = quantization_.getSelectedId();
        if (id >= 1 && static_cast<std::size_t>(id) <= quantizations_.size()) {
            grid_.set_launch_quantization(quantizations_[static_cast<std::size_t>(id) - 1]);
        }
    };
    quantization_.setTitle("Launch quantization");
    addAndMakeVisible(quantization_);
    next_actions_.setTooltip("Whether clips do their Next Actions");
    next_actions_.onClick = [this] { grid_.set_next_actions(next_actions_.getToggleState()); };
    addAndMakeVisible(next_actions_);

    perform_.setTooltip("Large, for playing live");
    perform_.setConnectedEdges(juce::Button::ConnectedOnRight);
    build_.setTooltip("Everything, for making tracks");
    build_.setConnectedEdges(juce::Button::ConnectedOnLeft);
    for (const auto& [button, layout] :
         {std::pair{&perform_, WindowLayout::perform}, {&build_, WindowLayout::build}}) {
        button->onClick = [this, layout] {
            if (on_layout) {
                on_layout(layout);
            }
        };
        addAndMakeVisible(button);
    }
    lock_.setTooltip("Holds back edits by accident; playing goes on");
    lock_.onClick = [this] { session_.edit_lock().set(lock_.getToggleState()); };
    addAndMakeVisible(lock_);
    patch_view_.setTooltip("Shows the mappings as cables, to patch by hand");
    patch_view_.onClick = [this] {
        change_patch({patch_view_.getToggleState(), patch_.all, patch_.opacity});
    };
    addAndMakeVisible(patch_view_);
    cables_of_selected_.setTitle("Cables of the selected module");
    cables_of_selected_.setTooltip("Shows the cables of the selected module only");
    cables_of_selected_.setConnectedEdges(juce::Button::ConnectedOnRight);
    cables_of_selected_.onClick = [this] { change_patch({patch_.on, false, patch_.opacity}); };
    cables_of_all_.setTitle("Cables of all CV");
    cables_of_all_.setTooltip("Shows the cables of all CV; the selected one's are stronger");
    cables_of_all_.setConnectedEdges(juce::Button::ConnectedOnLeft);
    cables_of_all_.onClick = [this] { change_patch({patch_.on, true, patch_.opacity}); };
    cable_opacity_.setSliderStyle(juce::Slider::LinearHorizontal);
    cable_opacity_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    cable_opacity_.setRange(0.0, 100.0, 1.0);
    cable_opacity_.setTitle("Cable opacity");
    cable_opacity_.setTooltip("How strongly the cables cover what is under them");
    cable_opacity_.onValueChange = [this] {
        change_patch({patch_.on, patch_.all, juce::roundToInt(cable_opacity_.getValue())});
    };
    addChildComponent(cables_of_selected_);
    addChildComponent(cables_of_all_);
    addChildComponent(cable_opacity_);
    show_patch(patch_);

    show_state();
    startTimerHz(refreshes_per_second);
}

TransportBar::~TransportBar()
{
    stopTimer();
}

void TransportBar::show_patch(const Patch& patch)
{
    patch_ = patch;
    patch_view_.setToggleState(patch.on, juce::dontSendNotification);
    cables_of_selected_.setToggleState(!patch.all, juce::dontSendNotification);
    cables_of_all_.setToggleState(patch.all, juce::dontSendNotification);
    cable_opacity_.follow(patch.opacity);
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &cables_caption_, &cables_of_selected_, &cables_of_all_, &cable_opacity_}) {
        part->setVisible(patch.on);
    }
    resized();
}

void TransportBar::show_layout(WindowLayout layout)
{
    perform_.setToggleState(layout == WindowLayout::perform, juce::dontSendNotification);
    build_.setToggleState(layout == WindowLayout::build, juce::dontSendNotification);
}

void TransportBar::show_selected(const juce::String& tag)
{
    cables_of_selected_.setButtonText(tag.isEmpty() ? juce::String("-") : tag);
}

void TransportBar::change_patch(Patch patch)
{
    if (patch != patch_) {
        show_patch(patch);
        if (on_patch) {
            on_patch(patch);
        }
    }
}

void TransportBar::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::bar));
}

void TransportBar::paintOverChildren(juce::Graphics& g)
{
    if (song_drives_) {
        // As beside a control that has automation.
        parts::paint_bent_line(g,
                               juce::Rectangle<int>(tempo_.getRight() - 36, tempo_.getY() + 4, 14, 9)
                                   .toFloat(),
                               look::ink);
    }
}

void TransportBar::resized()
{
    // Fixed widths, from the left: at the least window size there is still room at the
    // right for the layout, Patch view and Lock (UI-56).
    auto area = getLocalBounds().withTrimmedLeft(4);
    const auto place = [&area](juce::Component& part, int width, int space) {
        part.setBounds(area.removeFromLeft(width).withSizeKeepingCentre(width, 36));
        area.removeFromLeft(space);
    };
    // The menus' names have room on both sides.
    float names = 0.0F;
    for (const auto& name : menus_.getModel()->getMenuBarNames()) {
        names += parts::width_of(name, parts::font()) + menu_name_room;
    }
    menus_.setBounds(area.removeFromLeft(juce::roundToInt(names)).withSizeKeepingCentre(
        juce::roundToInt(names), 28));
    area.removeFromLeft(4);
    // Where there is no room for all of it: without the number of the metronome's volume, and
    // closer; then the signs alone at the right; then without the metronome's volume.
    const int record_room = RecordButton::with_words + RecordMenuButton::width;
    const auto fits = [&](bool roomy_there, bool words_there) {
        // Up to the end of Next Actions, and from Perform on.
        const int left = area.getX() + record_room + KeepButton::width + (roomy_there ? 1014 : 907);
        const int cables = !patch_.on ? 0 : words_there && roomy_there ? 130 : 70;
        return left + (words_there ? 314 : 198) + MapControllersButton::width + 6 + cables <= getWidth();
    };
    const bool roomy = fits(true, true);
    const bool words = roomy || fits(false, true);
    const bool volume = words || fits(false, false);
    // At the least width with the cables' controls there, Map Controllers is in the View menu.
    const bool maps = volume || !patch_.on;
    const int close = roomy ? 0 : 4;
    // Its room and that of Keep are always the same, so that Play stays where it is.
    auto record = area.removeFromLeft(record_room).withSizeKeepingCentre(record_room, 36);
    record_menu_.setBounds(record.removeFromRight(RecordMenuButton::width));
    record_.setBounds(record_.state() == RecordButton::State::off
                          ? record.removeFromRight(RecordButton::without_words)
                          : record);
    area.removeFromLeft(roomy ? 8 : 4);
    place(keep_, KeepButton::width, 4);
    place(play_, 46, 4);
    place(stop_, 46, 10 - close);
    place(stop_all_sound_, 92 - close, 12 - close);
    place(position_, 104, 8 - close);
    place(tempo_, 138, 12 - close);
    release_tempo_.setBounds(tempo_.getRight() - 61, tempo_.getY() + 7, 66, 22);
    clock_.setBounds(tempo_.getRight() - 48, tempo_.getY() + 2, 60, 14);

    // A setting under its caption.
    const auto settings = [&area, roomy](juce::Label& caption, int width) {
        auto place_of = area.removeFromLeft(width);
        area.removeFromLeft(roomy ? 8 : 5);
        caption.setBounds(place_of.removeFromTop(20).withTrimmedTop(5));
        return place_of.withHeight(24);
    };
    // At the least width there is no room: it is in the File menu.
    sync_caption_.setVisible(volume);
    sync_button_.setVisible(volume);
    if (volume) {
        sync_button_.setBounds(settings(sync_caption_, 66));
    }
    auto signature = settings(signature_caption_, volume ? 84 : 74);
    release_signature_.setBounds(signature_caption_.getBounds().withWidth(volume ? 76 : 66).withHeight(17)
                                     .translated(0, -1));
    numerator_.setBounds(signature.removeFromLeft(volume ? 30 : 26));
    over_.setBounds(signature.removeFromLeft(volume ? 10 : 8));
    denominator_.setBounds(signature);
    quantization_.setBounds(settings(quantization_caption_, roomy ? 92 : 72));
    metronome_volume_.setTextBoxStyle(
        roomy ? juce::Slider::TextBoxRight : juce::Slider::NoTextBox, false, roomy ? 42 : 0,
        roomy ? 24 : 0);
    auto metronome = settings(metronome_caption_, roomy ? 128 : volume ? 76 : 56);
    metronome_.setBounds(metronome.removeFromLeft(36));
    metronome.removeFromLeft(4);
    metronome_volume_.setBounds(volume ? metronome : juce::Rectangle<int>());
    next_actions_.setBounds(settings(next_actions_caption_, 72).withWidth(58));

    // From the right: how the window is used.
    auto right = getLocalBounds().withTrimmedRight(8);
    // Their signs alone where there is no room.
    const int lock = words ? 62 : 32;
    const int patch = words ? 96 : 32;
    lock_.setBounds(right.removeFromRight(lock).withSizeKeepingCentre(lock, 32));
    right.removeFromRight(6);
    map_controllers_.setVisible(maps);
    if (maps) {
        map_controllers_.setBounds(right.removeFromRight(MapControllersButton::width)
                                       .withSizeKeepingCentre(MapControllersButton::width, 32));
        right.removeFromRight(6);
    }
    patch_view_.setBounds(right.removeFromRight(patch).withSizeKeepingCentre(patch, 32));
    right.removeFromRight(8);
    const int layouts_width = words ? 126 : 104;
    auto layouts = right.removeFromRight(layouts_width).withSizeKeepingCentre(layouts_width, 32);
    perform_.setBounds(layouts.removeFromLeft(words ? 70 : 59));
    build_.setBounds(layouts);
    right.removeFromRight(volume ? 8 : 0);
    // The opacity stands beside the choice, or over it in place of the caption.
    auto cables = right.removeFromRight(roomy ? 122 : 62);
    auto caption = cables.removeFromTop(20);
    cables = cables.withHeight(24);
    cables_of_selected_.setBounds(cables.removeFromLeft(30));
    cables_of_all_.setBounds(cables.removeFromLeft(32));
    cables_caption_.setBounds(roomy ? caption.withTrimmedTop(5) : juce::Rectangle<int>());
    cable_opacity_.setBounds(roomy ? cables.withTrimmedLeft(4) : caption.withTrimmedTop(2).withTrimmedLeft(volume ? 0 : 14));
}

void TransportBar::map_with(ControllerMapModel& controllers,
                            std::function<void(const std::string&)> picked)
{
    controllers_ = &controllers;
    map_controllers_.setTooltip("Joins the knobs and pads of controllers to what they are to move");
    map_controllers_.onClick = [this] {
        if (on_map_controllers) {
            on_map_controllers();
        }
    };
    addAndMakeVisible(map_controllers_);
    const auto add = [this, picked](CommandId command, juce::Component& over,
                                    const juce::String& name) {
        auto& made = *mapped_commands_.emplace_back(std::make_unique<MappedCommand>());
        made.command = command;
        made.over = &over;
        made.map.setTitle("Map " + name);
        made.map.onClick = [this, command, picked] { picked(controllers_->pick(command)); };
        addChildComponent(made.map);
    };
    add(record_command, record_, "Record");
    add(keep_command, keep_, "Keep what was played");
    add(play_stop_command, play_, "Play");
    add(stop_all_sound_command, stop_all_sound_, "Stop all sound");
}

void TransportBar::share_tempo(TempoSyncModel& sync)
{
    sync_ = &sync;
    show_state();
}

void TransportBar::timerCallback()
{
    show_state();
}

TransportBar::PositionField::PositionField()
{
    // A click elsewhere leaves it as it is: it has gone on meanwhile.
    setEditable(false, true, true);
    setWantsKeyboardFocus(true);
    setMouseClickGrabsKeyboardFocus(false);
}

bool TransportBar::PositionField::keyPressed(const juce::KeyPress& key)
{
    if (key != juce::KeyPress::returnKey) {
        return false;
    }
    showEditor();
    return true;
}

void TransportBar::show_state()
{
    const auto state = transport_.state();
    play_.setToggleState(state.playing || state.count_in > 0, juce::dontSendNotification);
    using Recorder = RecordModel::State;
    const Recorder records = session_.recorder().state();
    const auto shown = records == Recorder::records ? RecordButton::State::records
                       : records == Recorder::off   ? RecordButton::State::off
                       : state.count_in > 0         ? RecordButton::State::counts
                                                    : RecordButton::State::waits;
    const bool moved = shown != record_.state();
    record_.show(shown, records == Recorder::records ? session_.recorder().recorded_tracks()
                                                     : session_.inputs().armed_count(),
                 state.count_in, session_.recorder().settings().punches);
    if (moved) {
        resized();
    }
    keep_.show(session_.kept().minutes());
    keep_.setVisible(session_.kept().remembers());
    lock_.setToggleState(session_.edit_lock().on(), juce::dontSendNotification); // from the menu
    const bool maps = controllers_ != nullptr && controllers_->on();
    map_controllers_.setToggleState(maps, juce::dontSendNotification);
    for (const auto& each : mapped_commands_) {
        const bool offered = maps && each->over->isVisible();
        each->map.offer_controllers(offered, offered ? controllers_->mark_of(each->command)
                                                 : std::string());
        each->map.setBounds(each->over->getBounds());
    }
    if (!position_.isBeingEdited()) {
        position_.setText(position_text(state.tick, state.meter), juce::dontSendNotification);
    }

    // An undo or a redo can change the tempo and the time signature under the
    // bar: show the Project's, unless the user is changing them.
    if (engine_.follows_clock() != follows_clock_) {
        follows_clock_ = !follows_clock_;
        tempo_.setEnabled(!follows_clock_);
        tempo_.setTooltip(follows_clock_
                              ? "The tempo of the MIDI input with Sync on. Turn that off in the "
                                "MIDI port settings to set the tempo here."
                              : "");
    }
    // Where the tempo is, it shows that it is not the clock's any more (SYNC-13).
    const bool lost = follows_clock_ && state.clock_lost;
    clock_.setVisible(follows_clock_);
    clock_.setText(lost ? "Clock lost" : "Clock", juce::dontSendNotification);
    clock_.setColour(juce::Label::textColourId, parts::to_juce(lost ? look::warning : look::ink));
    // The clock's tempo is not the Project's (SYNC-10).
    const double bpm = (follows_clock_ || project_.tempo_map().changes_tempo() ? state.tempo
                                                                                 : project_.tempo())
                           .bpm();
    tempo_.follow(bpm);
    if (sync_ != nullptr) {
        sync_button_.setButtonText(utf8(sync_->state()));
        sync_button_.setTooltip(utf8(sync_->about()));
        sync_button_.setToggleState(sync_->on(), juce::dontSendNotification);
    }
    const engine::TimeSignature signature = project_.tempo_map().changes_signature()
                                                ? state.meter.signature
                                                : project_.time_signature();
    release_tempo_.setVisible(state.tempo_held && !follows_clock_);
    if (release_tempo_.isVisible() != tempo_.getProperties().contains("unit_is_covered")) {
        if (release_tempo_.isVisible()) {
            tempo_.getProperties().set("unit_is_covered", true);
        } else {
            tempo_.getProperties().remove("unit_is_covered");
        }
        tempo_.repaint();
    }
    release_signature_.setVisible(state.time_signature_held);
    signature_caption_.setVisible(!state.time_signature_held);
    if (const bool drives = project_.tempo_map().changes_tempo() && !state.tempo_held
                            && !follows_clock_;
        drives != song_drives_) {
        song_drives_ = drives;
        repaint(tempo_.getBounds());
    }
    numerator_.follow(signature.numerator);
    denominator_.follow(signature.denominator);
    const auto chosen = std::ranges::find(quantizations_, grid_.launch_quantization());
    quantization_.follow(static_cast<int>(chosen - quantizations_.begin()) + 1);
    next_actions_.show(grid_.next_actions());
}

void TransportBar::change_time_signature()
{
    const engine::TimeSignature signature{.numerator = static_cast<std::int32_t>(numerator_.getValue()),
                                          .denominator = denominator_.getSelectedId()};
    if (!signature.valid()
        || signature
               == (project_.tempo_map().changes_signature() ? transport_.state().meter.signature
                                                            : project_.time_signature())) {
        return;
    }
    try {
        session_.set_time_signature(signature);
    } catch (const std::exception&) {
        // Checked above; nothing may escape into JUCE.
    }
}

} // namespace evenflow::app
