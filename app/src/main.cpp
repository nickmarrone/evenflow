// SPDX-License-Identifier: AGPL-3.0-or-later

// The Evenflow application: a window with the File menu, the Project, the
// engine, and the JACK client that connects the engine to the audio device
// (IO-1). Closing the window stops the JACK client, which releases the engine,
// before the app exits.

#include "audio_controller.hpp"
#include "tuner_window.hpp"
#include "parts.hpp"
#include <evenflow/app/window_frame.hpp>
#include <evenflow/app/look.hpp>
#include "chain_view.hpp"
#include "clip_view.hpp"
#include "detail_area.hpp"
#include "grid_view.hpp"
#include "export_window.hpp"
#include "bounce_window.hpp"
#include "browser_panel.hpp"
#include "preview_controls.hpp"
#include "drag_sign.hpp"
#include "find_panel.hpp"
#include "focus_keeper.hpp"
#include "history_window.hpp"
#include "juce_text.hpp"
#include "left_panel.hpp"
#include "media_link_actions.hpp"
#include "mixer_view.hpp"
#include "part_keys.hpp"
#include "patch_view.hpp"
#include "modulation_view.hpp"
#include "report_window.hpp"
#include "settings_folder.hpp"
#include "settings_pages.hpp"
#include "shared_scroll.hpp"
#include "problem_list.hpp"
#include "queued_input.hpp"
#include "record_panel.hpp"
#include "status_bar.hpp"
#include "timeline_view.hpp"
#include "transport_bar.hpp"
#include "tempo_sync_window.hpp"
#include "tuning_window.hpp"
#include "unused_files_window.hpp"
#include "typing.hpp"
#include "look_and_feel.hpp"
#ifdef EVENFLOW_HAS_WINDOW_PROBE
#include "window_probe.hpp"
#include "parts_sheet.hpp"
#include "scope_window.hpp"
#include "track_text.hpp"
#endif

#include <evenflow/app/app_commands.hpp>
#include <evenflow/app/app_preferences.hpp>
#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/clipboard.hpp>
#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/crash_handler.hpp>
#include <evenflow/app/edit_commands.hpp>
#include <evenflow/app/crash_report.hpp>
#include <evenflow/app/export_model.hpp>
#include <evenflow/app/history_model.hpp>
#include <evenflow/app/media_relink_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/note_editor_model.hpp>
#include <evenflow/app/plugin_editors_model.hpp>
#include <evenflow/app/presets_model.hpp>
#include <evenflow/app/plugin_manager.hpp>
#include <evenflow/app/command_mappings.hpp>
#include <evenflow/app/commands.hpp>
#include <evenflow/app/controller_answers.hpp>
#include <evenflow/app/midi_port_settings_model.hpp>
#include <evenflow/app/plugin_settings_model.hpp>
#include <evenflow/app/project_models.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/recent_projects.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/app/unsaved_changes_guard.hpp>
#include <evenflow/app/unsaved_projects.hpp>
#include <evenflow/app/upkeep.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/version.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <sys/utsname.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <functional>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace evenflow::app {
namespace {

const juce::String application_name = "Evenflow";

// For the terminal, when the X server cannot be reached: what is set, since a
// terminal opened through SSH or tmux often lacks what the desktop's have.
std::string no_screen_message()
{
    const auto setting = [](const char* name) {
        const char* value = std::getenv(name);
        return std::string(name)
               + (value != nullptr ? " is \"" + std::string(value) + "\"" : " is not set");
    };
    return "Evenflow found no screen to open its window on: the X server does not answer, or does "
           "not let it in. "
           + setting("DISPLAY") + ", and " + setting("XAUTHORITY")
           + ". Start Evenflow from a terminal of the desktop, or set both as they are there.";
}

// How the open Project's Timeline was looked at last, and where that is kept (UI-125).
struct TimelineLooks {
    std::function<TimelineLook()> last;
    std::function<void(const TimelineLook&)> keep;
};

// The window's content (UI-50): the transport bar at the top, the Grid with the mixer
// strips under it, the lower area, the left panel beside them, and the status bar with
// the problems (UI-22) and whether audio runs.
// What Find lists of the browser at the most: there can be a great many sounds.
constexpr std::size_t most_found_in_browser = 100;

class MainView final : public juce::Component,
                       public SourceGuide,
                       private EditWindow,
                       private juce::KeyListener,
                       private juce::FocusChangeListener {
public:
    // `open` is of `models`, and must outlive it.
    MainView(ProjectModels& models, OpenProjectModels& open, StatusModel& status,
             AudioController& audio, BrowserLibrary& library,
             juce::KeyListener& keys, juce::MenuBarModel& menus,
             std::function<void()> show_settings, FrameChoices& choices,
             std::function<void()> keep_choices, const TimelineLooks& looks)
        : choices_(choices), keep_choices_(std::move(keep_choices)), models_(models),
          keys_(keys), session_(models.session), clipboard_(open.clipboard), audio_(audio),
          modulation_model_(open.modulation), lanes_model_(open.lanes),
          perform_model_(open.perform), places_(open.places),
          timeline_editor_(open.timeline_editor),
          consolidator_(open.consolidator), freezing_(open.freezing), grid_tracks_(open.grid),
          transport_bar_(models.engine, session_, open.grid, menus),
          grid_(open.grid, models.clips, scroll_),
          chain_(models.chain, open.modulation, models.editors, models.presets, models.catalog, keys),
          modulation_(open.modulation, models.presets, open.curves),
          cv_(models.session, open.modulation),
          clip_(models.clips, models.notes, open.curves, open.modulation), scene_(open.grid), perform_(open.perform),
          controllers_(open.controllers), mappings_(open.controllers),
          detail_(open.grid, chain_, cv_, modulation_, clip_, scene_, perform_, open.modulation,
                  mappings_, open.controllers),
          browser_model_(library, models), browser_(browser_model_, library),
          preview_(models.engine, path_of(settings_folder())), preview_controls_(preview_),
          left_(open.modulation, models.engine, [&audio] { return audio.settings().cv_outputs(); }),
          mixer_(open.mixer, open.inputs, open.grid, open.modulation, scroll_),
          timeline_(open.timeline, open.timeline_editor, open.grid, open.mixer, open.inputs,
                    open.recorder, open.modulation,
                    open.lanes, open.takes, open.tempo, open.places, [&audio] { return audio.settings().cv_outputs(); }),
          status_(models.engine, session_, status),
          problems_(status), record_panel_(session_),
          media_(models.relink, [this](const std::string& message) { grid_.show_message(message); },
                 [this] { repaint(); }),
          edits_(session_, open, models.notes, *this)
    {
        follow_choices();
        // What a screen reader calls the parts of the window.
        transport_bar_.setTitle("Transport");
        grid_.setTitle("Grid");
        mixer_.setTitle("Mixer");
        timeline_.setTitle("Timeline");
        chain_.setTitle("Chain");
        modulation_.setTitle("CV");
        cv_.setTitle("CV modules");
        cv_.on_message = [this](const std::string& message) { grid_.show_message(message); };
        mappings_.setTitle("Mappings");
        mappings_.on_message = [this](const std::string& message) { grid_.show_message(message); };
        grid_.map_with(controllers_);
        transport_bar_.map_with(controllers_, [this](const std::string& message) {
            grid_.show_message(message);
        });
        transport_bar_.share_tempo(models.tempo_sync);
        transport_bar_.on_map_controllers = [this] { map_controllers(!controllers_.on()); };
        cv_.is_over_scope = [this](juce::Point<int> at) {
            return scope_shows()
                   && scope_window_->getScreenBounds().contains(cv_.localPointToGlobal(at));
        };
        cv_.on_offer_scope = [this](bool offered) {
            if (scope_window_ != nullptr) {
                scope_window_->page().offer(offered);
            }
        };
        cv_.on_scope = [this](const engine::ScopeSignal& signal) {
            open_scope(true);
            scope_window_->page().show(signal);
        };
        cv_.on_open_scope = [this](bool on) { open_scope(on); };
        cv_.on_details = [this](engine::ModulatorId module) {
            go_to(engine::ModulationSource{module});
        };
        clip_.setTitle("Clip");
        status_.setTitle("Status bar");
        problems_.setTitle("Problem list");
        find_.setTitle("Find");
        detail_.setTitle("Lower area");
        perform_.setTitle("Perform");
        grid_.list_sounding(perform_model_);
        grid_.list_places(places_);
        grid_.add_crossfader(open.mixer, open.modulation);
        perform_.on_message = [this](const std::string& message) { grid_.show_message(message); };
        left_.setTitle("Left panel");
        scene_.setTitle("Scene");
        addAndMakeVisible(left_);
        addAndMakeVisible(transport_bar_);
        addAndMakeVisible(grid_);
        addAndMakeVisible(detail_);
        addAndMakeVisible(mixer_);
        addChildComponent(timeline_); // over a part of the two
        addAndMakeVisible(status_);
        addChildComponent(patch_); // under the lists, over all the rest
        addChildComponent(problems_);
        addChildComponent(find_);
        addChildComponent(record_panel_); // under Record
        transport_bar_.on_record_menu = [this] {
            if (record_panel_.isVisible()) {
                record_panel_.close();
                return;
            }
            place_record_panel();
            record_panel_.open();
            transport_bar_.show_record_menu(true);
        };
        record_panel_.on_closed = [this] { transport_bar_.show_record_menu(false); };
        status_.on_settings = show_settings;
        status_.show_audio(audio_.runs_on());
        audio.on_status_changed = [this] { status_.show_audio(audio_.runs_on()); };
        audio.on_cue_output = [this] { mixer_.show_sides(); };
        // Missing media (AUD-50, UI-22): the same actions from the Grid's
        // menus, the clip area and the status bar.
        grid_.add_media_items = [this](juce::PopupMenu& menu) { media_.add_menu_items(menu); };
        grid_.link_file = [this](const std::filesystem::path& file) { media_.choose_file(file); };
        clip_.on_link_file = [this](const std::filesystem::path& file) { media_.choose_file(file); };
        clip_.on_search_folder = [this] { media_.search_folder(); };
        mixer_.hide_rows(choices_.hidden_rows);
        grid_.show_crossfader(mixer_.shows_sides());
        mixer_.on_height_changed = [this] {
            // Also when the number of Sends changes, which is no choice.
            if (const auto& hidden = mixer_.hidden_rows(); hidden != choices_.hidden_rows) {
                choices_.hidden_rows = hidden;
                keep_choices_();
                grid_.show_crossfader(mixer_.shows_sides());
            }
            resized();
        };
        mixer_.show_all_rows(choices_.strips_whole);
        mixer_.on_all_rows = [this](bool all) {
            choices_.strips_whole = all;
            mixer_.show_all_rows(all);
            changed();
        };
        timeline_.set_look(looks.last());
        timeline_.on_look_changed = [this, keep = looks.keep] {
            keep(timeline_.look());
        };
        timeline_.on_message = [this](const std::string& message) { grid_.show_message(message); };
        timeline_.on_copy = [this] { edits_.copy_take(); };
        timeline_.on_track_menu = [this] { grid_.show_track_menu(); };
        timeline_.on_clip_menu = [this] { show_clip_menu(); };
        grid_.show_freezing(freezing_);
        timeline_.show_freezing(freezing_);
        mixer_.show_freezing(freezing_);
        chain_.show_freezing(freezing_);
        grid_.on_bounce = [this](std::optional<engine::ClipId> clip) { show_bounce(clip); };
        grid_.show_message(freezing_.make_missing());
        timeline_.on_fold = [this](engine::TrackId group) { grid_.fold(group); };
        grid_.on_timeline = [this](bool shown) { show_timeline(shown); };
        grid_.on_carry = [this](Carry what, juce::Point<int> screen,
                                const CopiedClips& carried, bool free) {
            return carry(false, what, screen, carried, free);
        };
        timeline_.on_carry = [this](Carry what, juce::Point<int> screen,
                                    const CopiedClips& carried, bool free) {
            return carry(true, what, screen, carried, free);
        };
        grid_.show_row = [this](std::size_t track) { timeline_.reveal(track); };
        grid_.rows_in_sight = [this] { return timeline_.in_sight(); };
        grid_.rename_row = [this](engine::TrackId track) { timeline_.rename(track); };
        transport_bar_.on_patch = [this](const TransportBar::Patch& patch) {
            choices_.patch_view = patch.on;
            choices_.all_cables = patch.all;
            choices_.cable_opacity = patch.opacity;
            changed();
        };
        transport_bar_.on_layout = [this](WindowLayout layout) { show_layout(layout); };
        patch_.label_room = [this](int wanted) {
            return patch_.getLocalArea(&detail_, detail_.label_room(wanted));
        };
        patch_.on_message = [this](const std::string& message) { modulation_.say(message); };
        patch_.on_selected = [this](const juce::String& tag) { transport_bar_.show_selected(tag); };
        patch_.on_go = [this](const engine::ModulationDestination& to) { go_to(to); };
        left_.on_message = [this](const std::string& message) { modulation_.say(message); };
        left_.on_select = [this](const engine::ModulationSource& source) {
            if (detail_.shows_source() && !modulation_model_.has_own_view(source)) {
                go_to(source);
            }
        };
        left_.on_fold = [this] { open_left(!frame().left_open, choices_.browser); };
        browser_.setTitle("Browser");
        left_.add_browser(browser_);
        left_.on_browser = [this](bool shown) { open_left(true, shown); };
        left_.on_width_dragged = [this](int width) {
            choices_.browser_width = std::clamp(width, frame_left_least, browser_most(getWidth()));
            changed();
        };
        browser_.on_message = [this](const std::string& message) { grid_.show_message(message); };
        browser_.on_put = [this](const BrowserModel::Item& item) {
            if (const auto use = browser_model_.next_use(item)) {
                go_to(*use);
                return;
            }
            grid_.show_message(
                browser_model_.put(item, browser_model_.place_for(item, choices_.timeline)));
        };
        browser_.on_drag = [this](BrowserPanel::Drag what, const BrowserModel::Item& item,
                                  juce::Point<int> screen) { drag_from_browser(what, item, screen); };
        addChildComponent(drag_sign_);
        const auto preview = [this](const BrowserModel::Item& item) {
            const auto* const sound = std::get_if<BrowserModel::Sound>(&item.what);
            if (sound == nullptr || sound->midi) {
                preview_.stop();
                return;
            }
            const engine::TransportState now = models_.engine.transport().state();
            preview_.play(sound->file,
                          {.tempo = now.tempo, .signature = now.meter.signature});
        };
        browser_.on_chosen = preview;
        browser_.on_left = [this] { preview_.stop(); };
        preview_controls_.on_again = [this, preview] {
            if (const BrowserModel::Item* const item = browser_.chosen()) {
                preview(*item);
            }
        };
        preview_controls_.on_message = browser_.on_message;
        browser_.set_footer(&preview_controls_, PreviewControls::height);
        detail_.on_height_dragged = [this](int height) {
            choices_.own_lower_height() = std::max(1, height);
            // What the window has room for, so that a drag back moves it at once.
            choices_.own_lower_height() = frame().lower.height;
            changed();
        };
        detail_.on_fill = [this] { fill_or_restore(); };
        mixer_.on_message = [this](const std::string& message) { grid_.show_message(message); };
        grid_.is_over = [&mixer = open.mixer](std::size_t track) {
            return mixer.track_meter(track).clipped;
        };
        grid_.on_message = [this](const std::string& message) { status_.show_message(message); };
        session_.edit_lock().on_held_back = [this] {
            status_.show_message(EditLock::message);
        };
        status_.on_problems = [this] {
            if (problems_.isVisible()) {
                problems_.close();
            } else {
                problems_.open();
            }
        };
        find_.on_search = [this](const std::string& text) {
            auto found = session_.find(text);
            auto more = browser_model_.named(text, most_found_in_browser);
            found.insert(found.end(), std::make_move_iterator(more.begin()),
                         std::make_move_iterator(more.end()));
            return found;
        };
        find_.on_go = [this](const Found& to) { go_to(to); };
        find_.on_resize = [this] { place_find(); };
        problems_.on_resize = [this] { place_problems(); };
        problems_.is_searching = [this] { return media_.searching(); };
        problems_.on_act = [this, show_settings](StatusModel::Action action,
                                                 const StatusModel::Entry& entry,
                                                 juce::Component& from) {
            switch (action) {
            case StatusModel::Action::reload:
                // All that crashed (PLG-12); one by one on their track's chain.
                (void)session_.reload_crashed_plugins();
                break;
            case StatusModel::Action::search_folder:
                if (media_.searching()) {
                    media_.stop_searching();
                } else {
                    media_.search_folder();
                }
                break;
            case StatusModel::Action::link_file:
                if (const auto file = StatusModel::missing_file(entry, session_.project())) {
                    media_.link(*file, from);
                }
                break;
            case StatusModel::Action::settings: show_settings(); break;
            case StatusModel::Action::reset: break; // the list does that itself
            case StatusModel::Action::place_recordings:
                grid_.show_message(session_.place_found_recordings());
                break;
            case StatusModel::Action::leave_recordings: session_.leave_found_recordings(); break;
            }
        };
        // Space plays and stops from wherever the user last clicked, so a click
        // on a button does not make the button take the space bar.
        stop_buttons_taking_focus(*this);
        chain_.on_drag_away = [this](engine::DeviceId device, juce::Point<int> screen,
                                     ChainView::DragAway what) { drag_device(device, screen, what); };
        chain_.on_copy_layer = [this](engine::LayerId layer) {
            return clipboard_.copy_layer(layer);
        };
        chain_.on_change_table = [this](const std::string& output, const std::string& table,
                                        const std::optional<std::string>& name) {
            std::string trouble = audio_.change_pitch_table(output, table, name);
            return trouble.empty() && name
                       ? models_.chain.follow_pitch_table(output, table, *name)
                       : trouble;
        };
        chain_.on_tune_voices = [this](const ChainModel::Target& target) { tune_voices(target); };
        juce::Desktop::getInstance().addFocusChangeListener(this);
    }

    // The Scope (TOOL-61), in a window of its own, which keeps its place while it is closed.
    [[nodiscard]] bool scope_shows() const
    {
        return scope_window_ != nullptr && scope_window_->isVisible();
    }
    void open_scope(bool on)
    {
        if (on && scope_window_ == nullptr) {
            scope_window_ = std::make_unique<ScopeWindow>(
                "Scope", *this, keys_, session_, models_.engine, modulation_model_, [this] {
                    std::vector<std::string> names;
                    for (const engine::CvOutput& output : audio_.settings().cv_outputs()) {
                        names.push_back(output.name);
                    }
                    return names;
                });
            scope_window_->setResizeLimits(ScopePage::least_width, ScopePage::least_height, 4096,
                                           4096);
            scope_window_->on_closed = [this] {
                scope_window_->page().open(false);
                cv_.show_scope(false);
            };
            // Over the Grid, and not over the jacks that are dragged into it.
            const auto over = getScreenBounds();
            const auto place = scope_window_->getBounds().withCentre(over.getCentre());
            const int above = detail_.getScreenBounds().getY() - place.getHeight() - 8;
            scope_window_->setTopLeftPosition(place.getX(), std::max(over.getY() + 40, above));
        }
        if (on) {
            scope_window_->page().open(true);
            scope_window_->bring_forward();
        } else if (scope_shows()) {
            scope_window_->closeButtonPressed();
        }
        cv_.show_scope(on);
    }

    // The tuner (TUN-1), of this chain's pitch and gate device: a new one each time, since the
    // inputs may be others.
    void tune_voices(const ChainModel::Target& target)
    {
        tuner_window_.reset(); // it lets go of the outputs first
        TunerModel::Links links;
        links.device = [this, target] { return models_.chain.pitch_gate(target); };
        links.round_trip = [this](std::uint32_t input) {
            return static_cast<std::uint32_t>(audio_.round_trip_frames({input}));
        };
        links.keep = [this, target](const std::vector<TunerModel::Kept>& kept) -> std::string {
            const auto device = models_.chain.pitch_gate(target);
            if (!device) {
                return "The pitch and gate device is gone.";
            }
            std::vector<std::pair<std::string, engine::PitchTable>> tables;
            std::vector<ChainModel::VoiceTable> voices;
            for (const TunerModel::Kept& each : kept) {
                if (each.voice < device->voices.size() && device->voices[each.voice].pitch) {
                    tables.emplace_back(*device->voices[each.voice].pitch, each.table);
                    voices.emplace_back(each.voice, each.table.name);
                }
            }
            audio_.keep_pitch_tables(tables);
            return models_.chain.set_pitch_tables(target, voices);
        };
        tuner_window_ = std::make_unique<TunerWindow>("Tune voices", *this, keys_, models_.engine,
                                                      std::move(links),
                                                      audio_.settings().inputs.names());
        tuner_window_->on_closed = [this] { tuner_window_->page().stop(); };
        tuner_window_->bring_forward();
    }

    GridView& grid() { return grid_; }

    // Joins what controllers have to what they are to move (MAP-3).
    void map_controllers(bool on)
    {
        if (on) {
            controllers_.start();
        } else {
            controllers_.end();
        }
    }
    [[nodiscard]] bool maps_controllers() const { return controllers_.on(); }
    ControllerMapView& mappings() { return mappings_; }

    // ---- What moves a control (UI-92, UI-93) ----------------------------------
    [[nodiscard]] std::optional<Waiting> waiting_source() const override
    {
        const auto source = modulation_model_.waiting();
        if (!source) {
            return controllers_.on() ? std::optional(Waiting{.tag = {}, .controllers = true}) : std::nullopt;
        }
        return Waiting{.kind = source_kind(session_.project(), *source),
                       .tag = session_.project().tag_of(*source)};
    }
    [[nodiscard]] std::string
    controllers_of(const engine::ModulationDestination& destination) const override
    {
        return controllers_.mark_of(destination);
    }
    [[nodiscard]] std::optional<double>
    waits_at(const engine::ModulationDestination& destination) const override
    {
        return controllers_.waits_at(destination);
    }
    void list_sources(juce::Component& at, const ControlModulation& modulation) override
    {
        juce::PopupMenu menu;
        const juce::Component::SafePointer<MainView> self(this);
        if (modulation.lane && modulation.destination) {
            menu.addItem("Automation", [self, destination = *modulation.destination] {
                if (self != nullptr) {
                    self->show_lane(destination);
                }
            });
        }
        for (const ControlModulation::From& from : modulation.sources) {
            juce::PopupMenu::Item item(juce::String(from.tag) + "  "
                                       + utf8(modulation_model_.name_of(from.source))
                                       + (from.range ? " (Range)" : " (Offset)"));
            item.setColour(parts::to_juce(look::source_colour(from.kind)))
                .setAction([self, source = from.source] {
                    if (self != nullptr) {
                        self->go_to(source);
                    }
                });
            menu.addItem(item);
        }
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&at));
    }
    [[nodiscard]] bool shows_jacks(const juce::Component& part) const override
    {
        // The CV tab has jacks of its own.
        return choices_.patch_view && isParentOf(&part) && !cv_.isParentOf(&part);
    }
    // Perform or Build (UI-51). Only what is seen changes (UI-52).
    void show_layout(WindowLayout layout)
    {
        choices_.layout = layout;
        changed();
    }
    // The Timeline or the Grid (UI-120). Only what is seen changes.
    void show_timeline(bool shown)
    {
        const auto* const focused = juce::Component::getCurrentlyFocusedComponent();
        const bool had_keys = timeline_.isParentOf(focused) || grid_.hasKeyboardFocus(true);
        choices_.timeline = shown;
        if (choices_.lower_fills) {
            choices_.lower_fills = false; // both are out of sight
        }
        changed();
        if (had_keys) {
            focus_on(shown ? static_cast<juce::Component&>(timeline_) : grid_);
        }
    }
    // Clips dragged over the switch go to the other view (TED-19). True while they are there.
    bool carry(bool from_timeline, Carry what, juce::Point<int> screen, const CopiedClips& clips,
               bool free)
    {
        // The mouse has to rest there: on its way to a clip it can cross the other half.
        const auto over = grid_.switch_at(screen);
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (what != Carry::over || !over || *over == choices_.timeline) {
            over_switch_since_.reset();
        } else if (!over_switch_since_) {
            over_switch_since_ = now;
        } else if (now - *over_switch_since_ >= 250.0) {
            over_switch_since_.reset();
            show_timeline(*over);
        }
        const bool away = choices_.timeline != from_timeline;
        if (from_timeline) {
            grid_.carry(away ? what : Carry::leave, screen, clips);
        } else {
            timeline_.carry(away ? what : Carry::leave, screen, clips, free);
        }
        return away;
    }
    [[nodiscard]] TimelineView& timeline() { return timeline_; }
    // Patch view on or off (UI-94), as its button does.
    void switch_patch_view()
    {
        choices_.patch_view = !choices_.patch_view;
        changed();
    }
    // Shows the control of it, wherever it is (UI-97).
    void go_to(const engine::ModulationDestination& destination)
    {
        const engine::Project& project = session_.project();
        const auto track = [this](engine::TrackId id) {
            if (choices_.lower_fills) {
                fill_or_restore(); // the strips are out of sight
            }
            grid_.go_to(id);
        };
        const auto device = [this, &project](engine::DeviceId id) {
            if (const engine::Track* const on = project.track_with(id)) {
                grid_.go_to(on->id);
                detail_.show_chain();
                chain_.go_to(id);
            }
        };
        const auto layer = [this, &project](engine::LayerId id) {
            const engine::Track* const on = project.track_with(id);
            const engine::StackDevice* const stack = project.stack_of(id);
            if (on != nullptr && stack != nullptr) {
                grid_.go_to(on->id);
                detail_.show_chain();
                chain_.go_to(id, stack->id);
            }
        };
        std::visit(
            [&]<class To>(const To& to) {
                if constexpr (std::is_same_v<To, engine::NotesJackDestination>) {
                    std::visit(
                        [&]<class Id>(Id id) {
                            if constexpr (std::is_same_v<Id, engine::TrackId>) {
                                track(id);
                            } else if constexpr (std::is_same_v<Id, engine::LayerId>) {
                                layer(id);
                            } else {
                                go_to(engine::ModulationSource{id});
                            }
                        },
                        to.to);
                } else if constexpr (requires { to.track; }) {
                    track(to.track);
                } else if constexpr (requires { to.device; }) {
                    device(to.device);
                } else if constexpr (requires { to.stack; }) {
                    device(to.stack);
                } else if constexpr (requires { to.modulator; }) {
                    go_to(engine::ModulationSource{to.modulator});
                } else if constexpr (requires { to.macro; }) {
                    go_to(engine::ModulationSource{to.macro});
                } else if constexpr (requires { to.layer; }) {
                    layer(to.layer);
                } else if constexpr (std::is_same_v<To, engine::MainVolumeDestination>
                                     || std::is_same_v<To, engine::CrossfaderDestination>
                                     || std::is_same_v<To, engine::GrooveAmountDestination>) {
                    if (choices_.lower_fills) {
                        fill_or_restore(); // its fader is always there otherwise
                    }
                } else {
                    const auto& all = project.amounts();
                    const auto amount = std::ranges::find(all, to.amount,
                                                          &engine::ModulationAmount::id);
                    if (amount != all.end()) {
                        go_to(engine::ModulationSource{amount->source});
                    }
                }
            },
            destination);
    }
    void release(const engine::ModulationDestination& destination) override
    {
        modulation_model_.release(destination);
    }
    void show_lane(const engine::ModulationDestination& destination) override
    {
        if (choices_.layout == WindowLayout::perform) {
            grid_.show_message("Lanes are open in Build only.");
            return;
        }
        if (const std::string refused = lanes_model_.show(destination); !refused.empty()) {
            grid_.show_message(refused);
            return;
        }
        if (!choices_.timeline || choices_.lower_fills) {
            show_timeline(true);
        }
        timeline_.reveal_lane(destination);
    }
    void add_control_items(juce::PopupMenu& menu,
                           const engine::ModulationDestination& destination) override
    {
        if (engine::can_be_automated(destination) && session_.project().has(destination)) {
            menu.addItem("Show Automation",
                         [self = juce::Component::SafePointer<MainView>(this), destination] {
                             if (self != nullptr) {
                                 self->show_lane(destination);
                             }
                         });
        }
        const PerformModel::Choice choice = perform_model_.choice(destination);
        if (!choice.offered) {
            return;
        }
        juce::PopupMenu::Item item("Show in Perform"
                                   + (choice.why_not.empty()
                                          ? juce::String()
                                          : " (" + juce::String(choice.why_not) + ")"));
        item.setTicked(choice.shown)
            .setEnabled(choice.why_not.empty())
            .setAction([self = juce::Component::SafePointer<MainView>(this), destination,
                        show = !choice.shown] {
                if (self != nullptr) {
                    const std::string message =
                        self->perform_model_.show_in_perform(destination, show);
                    if (!message.empty()) {
                        self->grid_.show_message(message);
                    }
                }
            });
        menu.addItem(item);
    }
    // Shows its settings and mappings, wherever it is.
    void go_to(const engine::ModulationSource& source)
    {
        // Its track first, as only what is on the selected one is listed.
        const auto on = modulation_model_.track_owning(source);
        const auto shown = modulation_model_.view().track;
        if (on && !(shown && shown->track == on)) {
            grid_.go_to(*on);
        }
        modulation_model_.select(source);
        if (modulation_model_.has_own_view(source)) {
            detail_.show_source();
        } else {
            detail_.show_modules();
            cv_.go_to(std::get<engine::ModuleOutput>(source).module);
        }
    }

    // Esc ends the wait for what a Source is to move (UI-93), wherever the focus is.
    void parentHierarchyChanged() override
    {
        juce::Component* const window = getTopLevelComponent();
        if (window != keys_from_) {
            stop_listening();
            if (window != this) {
                keys_from_ = window;
                window->addKeyListener(this);
            }
        }
    }
    bool keyPressed(const juce::KeyPress& key, juce::Component*) override
    {
        if (key == juce::KeyPress::escapeKey && (patch_.cancel_drag() || cv_.cancel_drag())) {
            return true;
        }
        const auto shift = juce::ModifierKeys::shiftModifier;
        if (key == juce::KeyPress(juce::KeyPress::F6Key)
            || key == juce::KeyPress(juce::KeyPress::F6Key, shift, 0)) {
            next_area(key.getModifiers().isShiftDown());
            return true;
        }
        if (auto* const focused = juce::Component::getCurrentlyFocusedComponent();
            is_menu_key(key) && isParentOf(focused)) {
            key_mouse::open_menu(*focused, focused->getLocalBounds().getCentre());
            return true;
        }
        if (key == juce::KeyPress::escapeKey && !modulation_model_.waiting() && controllers_.on()) {
            controllers_.end();
            return true;
        }
        if (key != juce::KeyPress::escapeKey || !modulation_model_.waiting()) {
            return false;
        }
        modulation_model_.cancel_mapping();
        return true;
    }
    using juce::Component::keyPressed;
    void stop_listening()
    {
        if (keys_from_ != nullptr) {
            keys_from_->removeKeyListener(this);
        }
        keys_from_ = nullptr;
    }

    static constexpr std::size_t area_count = 8;
    [[nodiscard]] std::array<juce::Component*, area_count> areas()
    {
        return {&transport_bar_, &left_, &grid_, &timeline_,
                &mixer_, &detail_, &status_, &problems_};
    }
    // Gives the keys to the area, or to the first in it that takes them.
    static bool focus_on(juce::Component& area)
    {
        auto* const into = area.getWantsKeyboardFocus()
                               ? &area
                               : juce::KeyboardFocusTraverser().getDefaultComponent(&area);
        if (into == nullptr) {
            return false;
        }
        key_mouse::keys_went();
        into->grabKeyboardFocus();
        return true;
    }
    // From area to area, in the order they are read (UI-64). In one that was left before,
    // the keys go back to where they were.
    void next_area(bool back)
    {
        const auto all = areas();
        const auto count = static_cast<int>(all.size());
        const auto* const focused = juce::Component::getCurrentlyFocusedComponent();
        int at = back ? count : -1; // of the area that has the keys now
        for (int n = 0; n < count; ++n) {
            const auto* const area = all[static_cast<std::size_t>(n)];
            if (focused != nullptr && (area == focused || area->isParentOf(focused))) {
                at = n;
            }
        }
        for (int step = 1; step <= count; ++step) {
            const int to = ((at + (back ? -step : step)) % count + count) % count;
            juce::Component& area = *all[static_cast<std::size_t>(to)];
            if (!area.isShowing()) {
                continue;
            }
            auto* const before = left_at_[static_cast<std::size_t>(to)].getComponent();
            if (before != nullptr && before->isShowing() && before->isEnabled()) {
                key_mouse::keys_went();
                before->grabKeyboardFocus();
                return;
            }
            if (focus_on(area)) {
                return;
            }
        }
    }

    // The lower area fills the window, or gives the Grid its place back (UI-54).
    void fill_or_restore()
    {
        choices_.lower_fills = !choices_.lower_fills;
        changed();
    }

    ~MainView() override
    {
        tuner_window_.reset(); // the first: it plays through the engine and asks the chain
        scope_window_.reset();
        stop_listening();
        session_.edit_lock().on_held_back = nullptr;
        juce::Desktop::getInstance().removeFocusChangeListener(this);
        audio_.on_status_changed = nullptr;
        audio_.on_cue_output = nullptr;
    }

    // The commands for what is selected.
    EditCommands& edits() { return edits_; }
    void set_notes_edit_items(std::function<void(juce::PopupMenu&)> add)
    {
        clip_.set_notes_edit_items(std::move(add));
    }
    void set_clip_edit_items(std::function<void(juce::PopupMenu&)> add)
    {
        clip_items_ = std::move(add);
    }
    // They are in the Clip tab, and not on the notes.
    [[nodiscard]] bool keys_on_clip_settings() const { return part() == Part::clip; }

    // What the user chose for all Projects.
    void follow_choices()
    {
        timeline_editor_.set_automation_follows(session_.automation_follows());
    }
    void back_to_timeline() { grid_.selected_back_to_timeline(); }
    // Often, while the clips are rendered.
    void poll_consolidating()
    {
        const bool ran = consolidator_.running();
        const std::string failure = consolidator_.poll();
        if (ran && !consolidator_.running()) {
            grid_.show_message(failure.empty() ? "The clips are consolidated." : failure);
        }
        if (const std::string said = freezing_.poll(); !said.empty()) {
            grid_.show_message(said);
        }
    }
    // Of a clip in a Slot; or of what is selected on the Timeline, or else the tracks.
    void show_bounce(std::optional<engine::ClipId> clip)
    {
        const engine::Project& project = session_.project();
        std::vector<engine::TrackSpan> spans;
        if (const auto& time = timeline_editor_.time()) {
            for (const engine::TrackId track : time->tracks) {
                spans.push_back({.track = track, .from = time->from, .to = time->to});
            }
        } else {
            for (const engine::Track& track : project.tracks()) {
                if (const auto span =
                        engine::span_of(project, track.id, timeline_editor_.clips())) {
                    spans.push_back(*span);
                }
            }
        }
        if (bounce_window_ == nullptr) {
            bounce_window_ = std::make_unique<BounceWindow>("Bounce", *this, keys_, freezing_);
        }
        bounce_window_->page().begin(
            clip                                     ? offer_of_clip(project, *clip)
            : !spans.empty() && timeline_.isVisible() ? offer_of_spans(project, std::move(spans))
                                                      : offer_of_tracks(project, grid_tracks_.selected_track_ids()));
        bounce_window_->bring_forward();
    }
    // What a recording has come to (UI-130).
    void show_recorded(const RecordModel::Result& result)
    {
        if (result.written) {
            status_.show_message(result.message, "All back to Timeline",
                                 [this] { session_.grid().all_back_to_timeline(); },
                                 [this] { return session_.grid().any_can_go_back(); });
        } else {
            status_.show_message(result.message);
        }
    }
    void resized() override
    {
        const Frame now = frame();
        const auto place = [](juce::Component& area, const FrameArea& where) {
            area.setBounds(where.x, where.y, where.width, where.height);
        };
        transport_bar_.show_layout(choices_.layout);
        grid_.show_layout(choices_.layout);
        mixer_.show_layout(choices_.layout);
        detail_.show_layout(choices_.layout);
        left_.show_large(choices_.layout == WindowLayout::perform);
        left_.show_browser(choices_.browser);
        left_.show_open(now.left_open);
        detail_.show_filled(choices_.lower_fills);
        grid_.setVisible(!choices_.lower_fills);
        mixer_.setVisible(!choices_.lower_fills);
        timeline_.setVisible(choices_.timeline && !choices_.lower_fills);
        timeline_.show_layout(choices_.layout);
        grid_.show_timeline(choices_.timeline);
        mixer_.show_timeline(choices_.timeline);
        place(transport_bar_, now.transport);
        place(left_, now.left);
        place(grid_, now.grid);
        place(mixer_, now.strips);
        const auto rows = grid_.timeline_area() + grid_.getPosition();
        timeline_.setBounds(rows.withBottom(std::max(rows.getY(), mixer_.getBottom())));
        place(detail_, now.lower);
        place(status_, now.status);
        patch_.setBounds(getLocalBounds());
        left_.show_jacks(choices_.patch_view);
        transport_bar_.show_patch(
            {choices_.patch_view, choices_.all_cables, choices_.cable_opacity});
        patch_.show(choices_.patch_view, choices_.all_cables, choices_.cable_opacity);
        place_problems();
        place_find();
    }

    // ---- The browser (BRW-1) -------------------------------------------------------------

    [[nodiscard]] bool browser_open() const { return choices_.browser && frame().left_open; }
    void show_browser(bool shown) { open_left(shown, true); }
    // The left panel, open or folded, and what is in it.
    void open_left(bool open, bool browser)
    {
        const bool was = browser_open();
        const bool had_keys = browser_.hasKeyboardFocus(true);
        choices_.browser = browser;
        if (browser && choices_.layout == WindowLayout::perform) {
            choices_.browser_in_perform = open;
        } else {
            choices_.left_open = open;
        }
        changed();
        if (browser_open() && !was) {
            browser_.open();
        } else if (was && !browser_open()) {
            browser_.close();
            if (had_keys) {
                focus_on(choices_.timeline ? static_cast<juce::Component&>(timeline_) : grid_);
            }
        }
    }
    [[nodiscard]] static bool is_over(const juce::Component& part, juce::Point<int> screen)
    {
        return part.isShowing() && part.getScreenBounds().contains(screen);
    }
    // Where something dragged would be dropped.
    [[nodiscard]] BrowserModel::Place place_under(juce::Point<int> screen) const
    {
        using Place = BrowserModel::Place;
        std::optional<Place> place;
        if (is_over(detail_, screen)) {
            place = Place{.kind = Place::Kind::chain};
        } else if (is_over(timeline_, screen)) {
            place = timeline_.place_at(screen);
        } else if (is_over(grid_, screen)) {
            place = grid_.place_at(screen);
        }
        return place.value_or(Place{});
    }

    // A card of the Chain over another track, which takes it (TRK-40).
    void drag_device(engine::DeviceId device, juce::Point<int> screen, ChainView::DragAway what)
    {
        using Kind = BrowserModel::Place::Kind;
        if (what == ChainView::DragAway::back) {
            drag_sign_.setVisible(false);
            return;
        }
        const BrowserModel::Place to = place_under(screen);
        const auto& tracks = session_.project().tracks();
        const bool on_track = (to.kind == Kind::slot || to.kind == Kind::track
                               || to.kind == Kind::timeline)
                              && to.track < tracks.size();
        const ChainModel::Target target{
            .project = session_.generation(),
            .track = on_track ? tracks[to.track].id : engine::TrackId{}};
        if (what == ChainView::DragAway::drop) {
            drag_sign_.setVisible(false);
            if (on_track) {
                grid_.show_message(models_.chain.move_device(device, target));
            }
            return;
        }
        const engine::Track* const from = session_.project().track_with(device);
        if (from == nullptr) {
            return;
        }
        drag_sign_.show(utf8(device_name(*from->device(device))),
                        utf8(on_track ? models_.chain.move_refused(device, target)
                                      : std::string("A Device goes on a track.")),
                        getLocalPoint(nullptr, screen));
        drag_sign_.toFront(false);
    }

    void drag_from_browser(BrowserPanel::Drag what, const BrowserModel::Item& item,
                           juce::Point<int> screen)
    {
        if (what == BrowserPanel::Drag::end) {
            drag_sign_.setVisible(false);
            timeline_.fileDragExit({});
            return;
        }
        using Place = BrowserModel::Place;
        const Place to = place_under(screen);
        if (what == BrowserPanel::Drag::over) {
            drag_sign_.show(utf8(item.name), utf8(browser_model_.refused(item, to)),
                            getLocalPoint(nullptr, screen));
            drag_sign_.toFront(false);
            // Where a sound would be on the Timeline, a bar long until it is known.
            const auto at = timeline_.getLocalPoint(nullptr, screen);
            if (to.kind == Place::Kind::timeline
                && std::holds_alternative<BrowserModel::Sound>(item.what)) {
                timeline_.fileDragMove({}, at.x, at.y);
            } else {
                timeline_.fileDragExit({});
            }
        } else if (!is_over(browser_, screen)) { // back where it came from is no mistake
            grid_.show_message(browser_model_.put(item, to));
        }
    }

    // Finds something by its name (UI-77).
    void find() { find_.open(); }
    void add_place() { grid_.show_message(places_.add_here()); }
    void go_to(const Found& to)
    {
        if (choices_.lower_fills && to.kind != Found::Kind::device
            && to.kind != Found::Kind::source && to.kind != Found::Kind::browser) {
            fill_or_restore(); // the Grid is out of sight
        }
        switch (to.kind) {
        case Found::Kind::track:
        case Found::Kind::outboard: grid_.go_to(to.track); break;
        case Found::Kind::take:
            if (!choices_.timeline) {
                show_timeline(true);
            }
            grid_.go_to(to.track);
            timeline_.go_to_take(to.track, to.clip, to.position.value_or(0));
            break;
        case Found::Kind::scene: grid_.go_to(to.scene); break;
        case Found::Kind::clip:
            if (to.position) {
                if (!choices_.timeline) {
                    show_timeline(true);
                }
                grid_.go_to(to.track); // which unfolds the Groups
                timeline_.go_to(to.clip);
            } else {
                grid_.go_to(to.track, to.clip);
            }
            break;
        case Found::Kind::device:
            grid_.go_to(to.track);
            detail_.show_chain();
            chain_.go_to(to.device);
            break;
        case Found::Kind::source: go_to(to.modulator); break;
        case Found::Kind::place:
            if (!choices_.timeline) {
                show_timeline(true);
            }
            timeline_.go_to_place(to.place);
            break;
        case Found::Kind::browser:
            show_browser(true);
            browser_.go_to(to);
            break;
        }
    }

    void place_record_panel()
    {
        const auto under = getLocalArea(&transport_bar_, transport_bar_.record_bounds());
        record_panel_.setBounds(under.getX(), under.getBottom() + 4, RecordPanel::width,
                                RecordPanel::height);
    }

    // Under the transport bar, in the middle.
    void place_find()
    {
        const Frame now = frame();
        const int width = std::min(FindPanel::widest, getWidth() - 16);
        find_.setBounds((getWidth() - width) / 2, now.transport.bottom() + 8, width,
                        find_.wanted_height());
    }

    // Over the lower left, as high as it needs to be, up to the transport bar.
    void place_problems()
    {
        const Frame now = frame();
        const int margin = 8;
        const int width = std::min(ProblemList::widest, getWidth() - 2 * margin);
        problems_.setSize(width, problems_.getHeight()); // which its rows' heights go by
        const int room = now.status.y - now.transport.bottom() - 2 * margin;
        const int height = std::min(problems_.wanted_height(), std::max(0, room));
        problems_.setBounds(margin, now.status.y - 2 - height, width, height);
    }

private:
    static void stop_buttons_taking_focus(juce::Component& parent)
    {
        for (auto* child : parent.getChildren()) {
            if (auto* button = dynamic_cast<juce::Button*>(child)) {
                button->setMouseClickGrabsKeyboardFocus(false);
            }
            stop_buttons_taking_focus(*child);
        }
    }

    // ---- What the commands of the Edit menu ask (EditWindow) ------------------
    // For the clips of the Timeline that are selected.
    void show_clip_menu()
    {
        juce::PopupMenu menu;
        if (clip_items_) {
            clip_items_(menu);
        }
        clip_.add_shared_items(menu);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&timeline_).withMousePosition());
    }
    [[nodiscard]] Part part() const override
    {
        // globalFocusChanged() comes some time after the focus moved, and a key may come
        // before it: so what has the focus now is looked at first.
        const Part part =
            part_with(juce::Component::getCurrentlyFocusedComponent()).value_or(part_);
        const bool gone = (part == Part::clips || part == Part::takes) && !timeline_.isVisible();
        return gone ? Part::grid : part;
    }
    [[nodiscard]] bool timeline_chosen() const override { return choices_.timeline; }
    [[nodiscard]] bool timeline_shows() const override { return timeline_.isVisible(); }
    [[nodiscard]] std::optional<engine::ModulatorId> module_selected() const override
    {
        return cv_.isVisible() ? cv_.selected() : modulation_.modulator_shown();
    }
    void say(Part part, const std::string& message) override
    {
        if (part == Part::chain) {
            chain_.say(message);
        } else if (part == Part::modulation) {
            modulation_.say(message);
        } else {
            grid_.show_message(message);
        }
    }
    void duplicate(Part part) override
    {
        if (part == Part::chain) {
            chain_.duplicate_selected();
        } else if (part == Part::grid) {
            grid_.duplicate_selected();
        } else if (cv_.isVisible()) {
            cv_.duplicate_selected();
        } else {
            modulation_.duplicate_shown();
        }
    }
    void remove(Part part) override
    {
        if (part == Part::chain) {
            chain_.remove_selected();
        } else if (part == Part::grid) {
            grid_.delete_selected();
        } else if (cv_.isVisible()) {
            cv_.remove_selected();
        } else {
            modulation_.remove_shown();
        }
    }
    void pasted(const std::string& message) override { grid_.pasted(message); }
    void log(const std::string& fault) override { juce::Logger::writeToLog(fault); }
    [[nodiscard]] bool notes_show() const override { return clip_.shows_notes(); }
    void show_notes(const NoteEditorModel::Result& done) override { clip_.show_notes(done); }
    [[nodiscard]] bool can_crop_clip() const override { return clip_.can_crop(); }
    void crop_clip() override { clip_.crop(); }
    [[nodiscard]] bool can_quantize_clip() const override { return clip_.can_quantize(); }
    void quantize_clip() override { clip_.quantize(); }

    [[nodiscard]] Frame frame() const
    {
        const bool perform = choices_.layout == WindowLayout::perform;
        return frame_of(getWidth(), getHeight(), choices_,
                        {.strips_least = mixer_.least_height(),
                         .strips_whole = perform ? mixer_.height_in_perform()
                                                 : mixer_.wanted_height(),
                         .lower_least = perform ? DetailArea::min_height_in_perform
                                                : DetailArea::min_height,
                         .lower_wanted = perform ? DetailArea::wanted_height_in_perform
                                                 : DetailArea::wanted_height});
    }

    void changed()
    {
        resized();
        keep_choices_();
    }

    void globalFocusChanged(juce::Component* focused) override
    {
        if (const auto part = part_with(focused)) {
            part_ = *part;
        }
        if (focused == nullptr || !isParentOf(focused)) {
            return;
        }
        const auto all = areas();
        for (std::size_t n = 0; n < all.size(); ++n) {
            if (all[n] == focused || all[n]->isParentOf(focused)) {
                left_at_[n] = focused;
            }
        }
        // What Tab goes to is brought into sight; what is clicked is there already.
        if (juce::Component::isMouseButtonDownAnywhere()) {
            return;
        }
        for (auto* part = focused; part != nullptr && part != this;) {
            auto* const view = part->findParentComponentOfClass<juce::Viewport>();
            if (view == nullptr || view->getViewedComponent() == nullptr) {
                break;
            }
            const auto bounds =
                view->getViewedComponent()->getLocalArea(focused, focused->getLocalBounds())
                    .expanded(8);
            const auto seen = view->getViewArea();
            const auto along = [](int from, int size, int least, int most) {
                return least < from ? least : most > from + size ? std::min(least, most - size) : from;
            };
            view->setViewPosition(
                along(seen.getX(), seen.getWidth(), bounds.getX(), bounds.getRight()),
                along(seen.getY(), seen.getHeight(), bounds.getY(), bounds.getBottom()));
            part = view;
        }
    }

    // The part that `focused` is in; none for a menu or another window, which takes the
    // focus for a while.
    [[nodiscard]] std::optional<Part> part_with(const juce::Component* focused) const
    {
        const auto within = [focused](const juce::Component& of) {
            return focused == &of || of.isParentOf(focused);
        };
        if (focused == nullptr || !isParentOf(focused)) {
            return std::nullopt;
        }
        return timeline_.on_clips()  ? Part::clips
               : timeline_.on_takes() ? Part::takes
               : within(grid_) || within(timeline_) ? Part::grid
               : within(chain_)      ? Part::chain
               : within(modulation_) || within(cv_) ? Part::modulation
               : within(clip_) ? (clip_.within_notes(*focused) ? Part::notes : Part::clip)
                                     : Part::other;
    }

    Part part_ = Part::grid; // clicked last
    std::optional<double> over_switch_since_; // clips are dragged there, in ms
    // Where the keys were last in each area (next_area()).
    std::array<juce::Component::SafePointer<juce::Component>, area_count> left_at_;
    juce::Component::SafePointer<juce::Component> keys_from_; // the window
    FrameChoices& choices_;
    std::function<void()> keep_choices_;
    ProjectModels& models_;
    juce::KeyListener& keys_;
    std::unique_ptr<TunerWindow> tuner_window_;
    std::unique_ptr<ScopeWindow> scope_window_;
    ProjectSession& session_;
    Clipboard& clipboard_;
    AudioController& audio_;
    ModulationModel& modulation_model_;
    LanesModel& lanes_model_;
    PerformModel& perform_model_;
    PlacesModel& places_;
    TimelineEditor& timeline_editor_;
    Consolidator& consolidator_;
    FreezeModel& freezing_;
    GridModel& grid_tracks_;
    std::unique_ptr<BounceWindow> bounce_window_;
    // Shared by the Grid and the mixer, so the strips scroll with the columns.
    SharedScroll scroll_;
    TransportBar transport_bar_;
    GridView grid_;
    ChainView chain_;
    ModulationView modulation_;
    CvView cv_;
    ClipView clip_;
    std::function<void(juce::PopupMenu&)> clip_items_;
    SceneView scene_;
    PerformView perform_;
    ControllerMapModel& controllers_;
    ControllerMapView mappings_;
    DetailArea detail_; // shows the seven views above
    BrowserModel browser_model_;
    BrowserPanel browser_;
    BrowserPreview preview_;
    PreviewControls preview_controls_;
    DragSign drag_sign_;
    LeftPanel left_;
    PatchView patch_{modulation_model_, left_};
    MixerView mixer_;
    TimelineView timeline_;
    StatusBar status_;
    ProblemList problems_;
    RecordPanel record_panel_;
    FindPanel find_;
    MediaLinkActions media_;
    EditCommands edits_;
};

// The commands of the File menu (PRJ-1, PRJ-11).

// The menu bar: File, with New, Open, Save, Save As, Export and Quit; Edit, with the
// shortcuts' actions and the actions for what is selected in the Grid, which
// the window supplies (they depend on the selection, so the menu is built
// each time it opens); and View, with what hides the plugins' windows (PLG-30).
class MenuBar final : public juce::MenuBarModel {
public:
    // `open_items` adds other Projects to open and to start with (PRJ-57, PRJ-58), and
    // `project_items` what the Project has settings for (TOOL-42).
    MenuBar(juce::ApplicationCommandManager& commands,
            std::function<void(juce::PopupMenu&)> open_items,
            std::function<void(juce::PopupMenu&)> grid_items,
            std::function<void(juce::PopupMenu&)> project_items)
        : commands_(commands), open_items_(std::move(open_items)),
          grid_items_(std::move(grid_items)),
          project_items_(std::move(project_items))
    {
        setApplicationCommandManagerToWatch(&commands_);
    }

    juce::StringArray getMenuBarNames() override { return {"File", "Edit", "View"}; }

    juce::PopupMenu getMenuForIndex(int index, const juce::String&) override
    {
        juce::PopupMenu menu;
        if (index == 1) {
            menu.addCommandItem(&commands_, undo_command);
            menu.addCommandItem(&commands_, redo_command);
            menu.addCommandItem(&commands_, history_command);
            menu.addCommandItem(&commands_, find_command);
            menu.addSeparator();
            menu.addCommandItem(&commands_, play_stop_command);
            menu.addCommandItem(&commands_, stop_all_sound_command);
            menu.addSeparator();
            // With a Group selected there are its items too: a menu as tall as the screen opens over
            // the pointer, and closes as the button is let go of.
            juce::PopupMenu launching;
            launching.addCommandItem(&commands_, launch_command);
            launching.addCommandItem(&commands_, stop_all_command);
            launching.addCommandItem(&commands_, all_back_command);
            launching.addCommandItem(&commands_, cancel_launches_command);
            launching.addCommandItem(&commands_, next_scene_command);
            launching.addCommandItem(&commands_, previous_scene_command);
            menu.addSubMenu("Launching", launching);
            menu.addSeparator();
            menu.addCommandItem(&commands_, cut_command);
            menu.addCommandItem(&commands_, copy_command);
            menu.addCommandItem(&commands_, paste_command);
            menu.addCommandItem(&commands_, duplicate_command);
            menu.addCommandItem(&commands_, delete_command);
            menu.addCommandItem(&commands_, select_all_command);
            // Of their own, so that the menu is not taller than the screen of a laptop.
            juce::PopupMenu timeline;
            timeline.addCommandItem(&commands_, split_command);
            timeline.addCommandItem(&commands_, nudge_back_command);
            timeline.addCommandItem(&commands_, nudge_forward_command);
            timeline.addCommandItem(&commands_, crossfade_command);
            timeline.addCommandItem(&commands_, reverse_command);
            timeline.addCommandItem(&commands_, dismiss_gaps_command);
            timeline.addCommandItem(&commands_, consolidate_command);
            timeline.addCommandItem(&commands_, quantize_command);
            timeline.addCommandItem(&commands_, take_tempo_command);
            timeline.addCommandItem(&commands_, crop_command);
            timeline.addCommandItem(&commands_, insert_time_command);
            timeline.addCommandItem(&commands_, remove_time_command);
            timeline.addSeparator();
            timeline.addCommandItem(&commands_, automation_follows_command);
            menu.addSubMenu("Clips and Time", timeline);
            juce::PopupMenu playing;
            playing.addCommandItem(&commands_, record_command);
            playing.addCommandItem(&commands_, arm_command);
            playing.addCommandItem(&commands_, punch_command);
            playing.addCommandItem(&commands_, keep_command);
            playing.addCommandItem(&commands_, record_scene_command);
            playing.addCommandItem(&commands_, record_below_command);
            playing.addSeparator();
            playing.addCommandItem(&commands_, to_start_command);
            playing.addCommandItem(&commands_, to_end_command);
            playing.addCommandItem(&commands_, loop_command);
            playing.addCommandItem(&commands_, loop_selection_command);
            playing.addCommandItem(&commands_, tap_command);
            playing.addSeparator();
            playing.addCommandItem(&commands_, back_command);
            playing.addCommandItem(&commands_, release_command);
            playing.addCommandItem(&commands_, lanes_command);
            juce::PopupMenu places;
            places.addCommandItem(&commands_, add_place_command);
            places.addCommandItem(&commands_, previous_place_command);
            places.addCommandItem(&commands_, next_place_command);
            places.addSeparator();
            for (int n = first_place_command; n <= last_place_command; ++n) {
                places.addCommandItem(&commands_, n);
            }
            playing.addSeparator();
            playing.addSubMenu("Places", places);
            menu.addSubMenu("Timeline", playing);
            juce::PopupMenu takes;
            takes.addCommandItem(&commands_, takes_command);
            takes.addCommandItem(&commands_, previous_take_command);
            takes.addCommandItem(&commands_, next_take_command);
            takes.addCommandItem(&commands_, delete_unused_takes_command);
            menu.addSubMenu("Takes", takes);
            menu.addCommandItem(&commands_, group_command);
            menu.addCommandItem(&commands_, ungroup_command);
            menu.addSeparator();
            grid_items_(menu);
            return menu;
        }
        if (index == 2) {
            menu.addCommandItem(&commands_, fill_command);
            menu.addCommandItem(&commands_, scope_command);
            menu.addSeparator();
            menu.addCommandItem(&commands_, perform_command);
            menu.addCommandItem(&commands_, build_command);
            menu.addSeparator();
            menu.addCommandItem(&commands_, timeline_command);
            menu.addCommandItem(&commands_, show_all_command);
            menu.addCommandItem(&commands_, show_selection_command);
            menu.addCommandItem(&commands_, zoom_in_command);
            menu.addCommandItem(&commands_, zoom_out_command);
            menu.addSeparator();
            menu.addCommandItem(&commands_, patch_view_command);
            menu.addCommandItem(&commands_, browser_command);
            menu.addCommandItem(&commands_, map_controllers_command);
            menu.addCommandItem(&commands_, lock_command);
            menu.addCommandItem(&commands_, plugin_windows_command);
            return menu;
        }
        menu.addCommandItem(&commands_, new_command);
        menu.addCommandItem(&commands_, open_command);
        open_items_(menu);
        menu.addSeparator();
        menu.addCommandItem(&commands_, save_command);
        menu.addCommandItem(&commands_, save_as_command);
        menu.addCommandItem(&commands_, collect_command);
        menu.addCommandItem(&commands_, remove_unused_command);
        menu.addSeparator();
        menu.addCommandItem(&commands_, export_command);
        menu.addSeparator();
        // Not in Edit, which with what is selected is as tall as a screen.
        menu.addCommandItem(&commands_, tuning_command);
        menu.addCommandItem(&commands_, tempo_sync_command);
        project_items_(menu);
        menu.addCommandItem(&commands_, settings_command);
        menu.addCommandItem(&commands_, report_command);
        menu.addSeparator();
        menu.addCommandItem(&commands_, juce::StandardApplicationCommandIDs::quit);
        return menu;
    }

    void menuItemSelected(int, int) override {}

private:
    juce::ApplicationCommandManager& commands_;
    std::function<void(juce::PopupMenu&)> open_items_;
    std::function<void(juce::PopupMenu&)> grid_items_;
    std::function<void(juce::PopupMenu&)> project_items_;
};

class MainWindow final : public juce::DocumentWindow {
public:
    MainWindow(ProjectModels& models, StatusModel& status, AudioController& audio,
               BrowserLibrary& library,
               juce::ApplicationCommandManager& commands, juce::MenuBarModel& menu,
               std::function<void()> show_settings, FrameChoices& choices,
               std::function<void()> keep_choices, TimelineLooks looks)
        : DocumentWindow(application_name,
                         juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                             juce::ResizableWindow::backgroundColourId),
                         DocumentWindow::allButtons),
          models_(models), status_(status), session_(models.session), audio_(audio),
          library_(library), commands_(commands), keys_(*commands.getKeyMappings()), menu_(menu),
          show_settings_(std::move(show_settings)), choices_(choices),
          keep_choices_(std::move(keep_choices)), looks_(std::move(looks))
    {
        setUsingNativeTitleBar(true);
        addKeyListener(&keys_);
        show_project();
        setResizable(true, true);
        // The least size is the content's (UI-53); the menus stand above it.
        setResizeLimits(frame_least_width, frame_least_height, 1 << 15, 1 << 15);
        // Tall enough for some rows of the Grid above the detail area, if
        // the screen is.
        int height = 900;
        if (const auto* screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
            height = std::min(height, juce::roundToInt(screen->userBounds.getHeight()) - 40);
        }
        centreWithSize(1440, std::max(height, frame_least_height));
        setVisible(true);
    }


    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;
    MainWindow(MainWindow&&) = delete;
    MainWindow& operator=(MainWindow&&) = delete;

    // Drops the view, which refers to the session's Project and models, before
    // they are replaced.
    void hide_project()
    {
        clearContentComponent();
        models_.close();
    }

    // Builds the view over the session's Project.
    void show_project()
    {
        // The old view goes first: it unhooks itself from the audio status.
        clearContentComponent();
        setContentOwned(new MainView(models_, models_.open(), status_, audio_, library_, keys_, menu_,
                                     show_settings_, choices_, keep_choices_,
                                     looks_),
                        false);
        view()->set_clip_edit_items([this](juce::PopupMenu& menu) {
            const auto add = [&](std::initializer_list<CommandId> commands) {
                for (const CommandId command : commands) {
                    menu.addCommandItem(&commands_, command);
                }
                menu.addSeparator();
            };
            add({cut_command, copy_command, paste_command, duplicate_command, delete_command});
            add({split_command, crossfade_command, reverse_command, consolidate_command,
                 take_tempo_command, dismiss_gaps_command});
            add({loop_selection_command, show_selection_command});
        });
        view()->set_notes_edit_items([this](juce::PopupMenu& menu) {
            for (const int command : {cut_command, copy_command, paste_command, duplicate_command}) {
                menu.addCommandItem(&commands_, command);
            }
        });
        show_title();
    }

    // The Grid in the window, or none while the Project is being replaced.
    GridView* grid()
    {
        MainView* const shown = view();
        return shown == nullptr ? nullptr : &shown->grid();
    }
    MainView* view() { return dynamic_cast<MainView*>(getContentComponent()); }

    // The window as the desktop knows it, for the plugins' windows to stay above.
    std::uint64_t desktop_id() const
    {
        auto* const peer = getPeer();
        return peer != nullptr ? reinterpret_cast<std::uintptr_t>(peer->getNativeHandle()) : 0;
    }

    void show_title()
    {
        const auto title =
            utf8(session_.title()) + " - " + application_name;
        setName(title);
        setTitle(title); // for screen readers
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

private:
    ProjectModels& models_;
    StatusModel& status_;
    ProjectSession& session_;
    AudioController& audio_;
    BrowserLibrary& library_;
    juce::ApplicationCommandManager& commands_;
    juce::KeyListener& keys_; // the keys of the menu commands
    juce::MenuBarModel& menu_;
    std::function<void()> show_settings_;
    FrameChoices& choices_;
    std::function<void()> keep_choices_;
    TimelineLooks looks_;
};

// The system and what it runs on, for a report.
std::string system_text()
{
    juce::String name;
    for (const juce::String& line : juce::StringArray::fromLines(
             juce::File("/etc/os-release").loadFileAsString())) {
        if (line.startsWith("PRETTY_NAME=")) {
            name = line.fromFirstOccurrenceOf("=", false, false).unquoted();
        }
    }
    utsname kernel{};
    (void)::uname(&kernel);
    const auto text = [](const char* of_kernel) { return juce::String::fromUTF8(of_kernel); };
    return (name + ", " + text(kernel.sysname) + " " + text(kernel.release) + " "
            + text(kernel.machine) + ", "
            + juce::SystemStats::getCpuModel() + ", "
            + juce::String(juce::SystemStats::getNumCpus()) + " threads")
        .toStdString();
}

class Application final : public juce::JUCEApplication,
                          private CommandWindow,
                          private juce::Timer {
public:
    const juce::String getApplicationName() override { return application_name; }
    const juce::String getApplicationVersion() override
    {
        return juce::String(std::string(engine::version()));
    }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise(const juce::String&) override
    {
        if (juce::Desktop::getInstance().isHeadless()) {
            // JUCE goes on without a screen, and crashes at the first window.
            std::cerr << no_screen_message() << std::endl;
            setApplicationReturnValue(1);
            quit();
            return;
        }
#if !EVENFLOW_SANITIZED
        (void)install_crash_handler(reports_.folder());
#endif
        juce::LookAndFeel::setDefaultLookAndFeel(&look_);
        focus_mark_ = std::make_unique<FocusMark>();
        focus_keeper_ = std::make_unique<FocusKeeper>();
        queued_input_ = std::make_unique<QueuedInput>();
        scratch_folder_ = make_scratch_folder();
        // The preferences the user left (UI-10); a file that cannot be read
        // means the defaults, and the window says so.
        std::string preferences_trouble;
        preferences_ = load_app_preferences(app_preferences_file(path_of(settings_folder())),
                                            &preferences_trouble)
                           .value_or(AppPreferences{});
        session_ = std::make_unique<ProjectSession>(
            engine_, path_of(scratch_folder_),
            engine::MediaServices{.from_disk = {.reader = std::make_shared<engine::DiskReader>()}},
            ProjectSession::Clock{},
            preferences_.default_launch_quantization);
        session_->set_round_trip([this](const std::vector<std::uint32_t>& inputs) {
            return audio_.round_trip_frames(inputs);
        });
        session_->set_output_latency([this] { return audio_.output_latency_frames(); });
        use_preferences();
        choices_ = load_frame_choices(path_of(settings_folder()));
        timeline_views_ = TimelineViews::load(path_of(settings_folder()));
        guard_ = std::make_unique<UnsavedChangesGuard>(*session_, prompts());
        load_midi_ports();
        audio_.start();
        commands_.registerAllCommandsForTarget(this);
        menu_ = std::make_unique<MenuBar>(commands_, [this](juce::PopupMenu& menu) {
            add_open_items(menu);
        }, [this](juce::PopupMenu& menu) {
            if (window_ != nullptr && window_->grid() != nullptr) {
                window_->grid()->populate_menu(menu);
            }
        }, [this](juce::PopupMenu& menu) {
            if (models_->opened() == nullptr) {
                return;
            }
            juce::PopupMenu limits;
            const double now = models_->opened()->modulation.cv_limit();
            for (const double volts : ModulationModel::cv_limits) {
                limits.addItem(utf8("\u00b1") + juce::String(juce::roundToInt(volts)) + " V", true,
                               now == volts, [this, volts] {
                                   if (OpenProjectModels* const open = models_->opened()) {
                                       (void)open->modulation.set_cv_limit(volts);
                                   }
                               });
            }
            menu.addSubMenu("CV of This Project Stops At", limits);
            menu.addSeparator();
        });
        start_plugin_scan();
        window_ = std::make_unique<MainWindow>(*models_, status_, audio_, *library_, commands_,
                                               *menu_,
                                               [this] { show_settings(); }, choices_,
                                               [this] { keep_choices(); },
                                               TimelineLooks{
                                                   [this] {
                                                       return session_->untitled()
                                                                  ? TimelineLook{}
                                                                  : timeline_views_.of(
                                                                        session_->project().folder());
                                                   },
                                                   [this](const TimelineLook& look) {
                                                       keep_timeline_look(look);
                                                   }});
        status_.replace(engine::ProblemKind::plugin_scan, plugins_->catalog().problems());
        if (!preferences_trouble.empty()) {
            status_.report(preferences_problem, "Using the default preferences: "
                                                    + preferences_trouble);
        }
        models_->editors.owner = [this] { return window_ != nullptr ? window_->desktop_id() : 0; };
        startTimer(1000); // autosave checks its interval (PRJ-20)
        upkeep_ = std::make_unique<Upkeep>(engine_, *session_, status_);
        upkeep_timer_.start(upkeep_milliseconds, [this] {
            poll_plugin_scan();
            upkeep_->tick();
            if (const std::string said =
                    models_->tempo_sync.follow(audio_.output_latency_frames());
                !said.empty() && window_ != nullptr && window_->grid() != nullptr) {
                window_->grid()->show_message(said);
            }
            models_->editors.follow();
        });
        edits_timer_.start(edits_milliseconds, [this] {
            if (OpenProjectModels* const open = models_->opened()) {
                try {
                    open->perform.follow_controllers();
                    if (const std::string said = open->controllers.follow();
                        !said.empty() && window_ != nullptr && window_->grid() != nullptr) {
                        window_->grid()->show_message(said);
                    }
                } catch (...) {
                    // An edit allocates, and is whole or not at all: the next turn tries again.
                }
            }
            follow_presses();
            session_->editor().poll();
            session_->poll_recordings();
            if (const auto result = session_->recorder().take_result()) {
                if (result->by_itself) {
                    status_.report({engine::ProblemKind::recording, 0, 0}, result->message);
                }
                if (main_view() != nullptr) {
                    main_view()->show_recorded(*result);
                }
            }
            if (const auto message = session_->slots().take_message(); message && main_view() != nullptr) {
                main_view()->show_recorded({.message = *message});
            }
            if (const auto message = session_->kept().take_message(); message && main_view() != nullptr) {
                main_view()->show_recorded({.message = *message});
            }
            if (main_view() != nullptr) {
                main_view()->poll_consolidating();
            }
            follow_saving();
            follow_actions();
        });
        keep_crash_state();
        offer_crash_report();
        if (has_template()) {
            start_new();
        }
        offer_unsaved_project();
#ifdef EVENFLOW_HAS_WINDOW_PROBE
        probe_ = std::make_unique<WindowProbe>();
        parts_sheet_ = open_parts_sheet_if_asked();
#endif
    }

    void shutdown() override
    {
        // Stops the audio thread and releases the engine before anything else
        // goes away.
        stopTimer();
#ifdef EVENFLOW_HAS_WINDOW_PROBE
        parts_sheet_.reset();
        probe_.reset();
#endif
        edits_timer_.stopTimer();
        upkeep_timer_.stopTimer();
        if (choices_timer_.running()) {
            save_choices();
        }
        upkeep_.reset();
        // A scan still running ends at once, even if a plugin hangs in it, so
        // quitting never waits for it (PLG-2).
        if (plugins_) {
            plugins_->cancel();
        }
        chooser_.reset();
        save_chooser_.reset();
        report_window_.reset();
        export_window_.reset();
        export_.reset();
        unused_files_window_.reset();
        tuning_window_.reset();
        tempo_sync_window_.reset();
        history_window_.reset();
        history_model_.reset();
        settings_window_.reset();
        plugin_settings_.reset();
        midi_ports_.reset();
        window_.reset();
        menu_.reset();
        models_.reset();
        plugins_.reset();
        audio_.stop();
        guard_.reset();
        session_.reset();
        // Media imported into a Project never saved goes with the app, but only
        // once the user has said so: quitting asks first (systemRequestedQuit),
        // and a quit that was never answered leaves the folder alone.
        if (quit_confirmed_) {
            scratch_folder_.deleteRecursively();
        }
        queued_input_.reset();
        focus_keeper_.reset();
        focus_mark_.reset();
        juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
    }

    // Quitting, from the menu, the window's close button or the system, asks
    // about unsaved changes first (UI-20); nothing is torn down until it is
    // answered.
    void systemRequestedQuit() override
    {
        if (export_ && export_->running()) {
            export_window_->bring_forward(); // it can be cancelled there
            return;
        }
        finish_typing();
        once_kept([this] {
            quit_confirmed_ = true;
            quit();
        });
    }

    // The keys of the Timeline (UI-137).
    // ---- The menus (ApplicationCommandTarget) -------------------------------

    void getAllCommands(juce::Array<juce::CommandID>& commands) override
    {
        JUCEApplication::getAllCommands(commands);
        for (const Command& command : all_commands()) {
            commands.add(command.id);
        }
    }

    void getCommandInfo(juce::CommandID id, juce::ApplicationCommandInfo& info) override
    {
        describe_command(id, info);
        if (const auto known = static_cast<CommandId>(id); find_command_of(known) != nullptr) {
            const CommandState state = app_commands_.state(known);
            info.setActive(state.can);
            // That it plays is seen in the transport bar; the menu has no tick for it.
            info.setTicked(known != play_stop_command && state.on.value_or(false));
        }
    }
    // What it is called, and its keys.
    void describe_command(juce::CommandID id, juce::ApplicationCommandInfo& info)
    {
        const auto command = juce::ModifierKeys::commandModifier;
        if (id >= first_place_command && id <= last_place_command) {
            const auto number = juce::String(id - first_place_command + 1);
            info.setInfo("Go to Place " + number,
                         "Goes to place " + number
                             + " along the Timeline, on the next boundary while it plays",
                         "Edit", 0);
            return;
        }
        switch (id) {
        case new_command:
            info.setInfo("New", "Starts a new Project", "File", 0);
            info.addDefaultKeypress('n', command);
            break;
        case open_command:
            info.setInfo("Open...", "Opens a Project folder", "File", 0);
            info.addDefaultKeypress('o', command);
            break;
        case save_command:
            info.setInfo("Save", "Saves the Project into its folder", "File", 0);
            info.addDefaultKeypress('s', command);
            break;
        case save_as_command:
            info.setInfo("Save As...", "Saves the Project into a new folder", "File", 0);
            info.addDefaultKeypress('s', command | juce::ModifierKeys::shiftModifier);
            break;
        case export_command:
            info.setInfo("Export...", "Renders the Timeline into audio files", "File", 0);
            break;
        case collect_command:
            info.setInfo("Collect Files Into Project", "Copies the files referenced in place into "
                         "the Project folder", "File", 0);
            break;
        case remove_unused_command:
            info.setInfo("Remove Unused Files...",
                         "Lists the files in the Project's media folder that nothing uses, and "
                         "moves those you tick to the trash",
                         "File", 0);
            break;
        case tuning_command:
            info.setInfo("Tuning...",
                         "The tuning of the Project and of its MIDI Tracks", "File", 0);
            break;
        case tempo_sync_command:
            info.setInfo("Tempo sync...",
                         "Shares the tempo and the beat with others on the network", "File", 0);
            break;
        case play_stop_command:
            info.setInfo("Play / Stop", "Starts the Transport, or halts it", "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::spaceKey, 0);
            break;
        case report_command:
            info.setInfo("Export Report...", "Shows what Evenflow is doing, to save as a file for "
                         "whoever looks for a fault", "File", 0);
            break;
        case settings_command:
            info.setInfo("Settings...", "Opens the audio, MIDI, plugin and general settings",
                         "File", 0);
            info.addDefaultKeypress(',', command);
            break;
        case undo_command: {
            // Named by the step it takes back (PRJ-30).
            const std::string step = session_ ? session_->history().undo_name() : std::string();
            info.setInfo(step.empty() ? juce::String("Undo") : "Undo " + juce::String(step),
                         "Takes back the last change to the Project", "Edit", 0);
            info.addDefaultKeypress('z', command);
            break;
        }
        case redo_command: {
            const std::string step = session_ ? session_->history().redo_name() : std::string();
            info.setInfo(step.empty() ? juce::String("Redo") : "Redo " + juce::String(step),
                         "Does again the change last taken back", "Edit", 0);
            info.addDefaultKeypress('z', command | juce::ModifierKeys::shiftModifier);
#ifndef JUCE_MAC
            info.addDefaultKeypress('y', command);
#endif
            break;
        }
        case history_command:
            info.setInfo("History...", "Lists the steps of the undo history, to jump to any of them",
                         "Edit", 0);
            break;
        case plugin_windows_command: {
            const bool hides = models_ != nullptr && models_->editors.any_shown();
            info.setInfo(hides ? "Hide Plugin Windows" : "Show Plugin Windows",
                         "Hides all the plugins' own windows, or shows them again", "View", 0);
            info.addDefaultKeypress('e', command | juce::ModifierKeys::shiftModifier);
            break;
        }
        case find_command:
            info.setInfo("Find...", "Finds a track, Scene, clip or device by its name", "Edit", 0);
            info.addDefaultKeypress('f', command);
            break;
        case browser_command:
            info.setInfo("Browser",
                         "Opens or closes the browser: sounds, Devices, plugins, presets and grooves",
                         "View", 0);
            info.addDefaultKeypress('b', command | juce::ModifierKeys::altModifier);
            break;
        case fill_command:
            info.setInfo("Fill Window with Lower Area",
                         "Makes the lower area fill the window, or brings the Grid back", "View", 0);
            info.addDefaultKeypress('l', command);
            break;
        case scope_command:
            info.setInfo("Scope", "Shows CV over time, in a window of its own", "View", 0);
            info.addDefaultKeypress('o', command | juce::ModifierKeys::shiftModifier);
            break;
        case perform_command:
        case build_command: {
            const bool perform = id == perform_command;
            info.setInfo(perform ? "Perform" : "Build",
                         perform ? "Large, for playing live" : "Everything, for making tracks",
                         "View", 0);
            break;
        }
        case timeline_command:
            info.setInfo("Timeline", "Shows the Timeline in place of the Grid, or the Grid again",
                         "View", 0);
            info.addDefaultKeypress('t', command);
            break;
        case show_all_command:
            info.setInfo("Show Whole Timeline", "Zooms so that all of it is in sight", "View", 0);
            break;
        case show_selection_command:
            info.setInfo("Show Selection", "Zooms to what is selected on the Timeline", "View", 0);
            break;
        case zoom_in_command:
        case zoom_out_command: {
            const bool in = id == zoom_in_command;
            info.setInfo(in ? "Zoom In" : "Zoom Out",
                         in ? "Shows less of the Timeline, larger" : "Shows more of the Timeline",
                         "View", 0);
            if (in) {
                info.addDefaultKeypress('=', command);
            } else {
                info.addDefaultKeypress('-', command);
            }
            break;
        }
        case patch_view_command:
            info.setInfo("Patch View", "Shows the mappings as cables, or hides them", "View", 0);
            break;
        case map_controllers_command:
            info.setInfo("Map Controllers",
                         "Joins the knobs and pads of controllers to what they are to move", "View", 0);
            info.addDefaultKeypress('m', command | juce::ModifierKeys::shiftModifier);
            break;
        case lock_command:
            info.setInfo("Lock", "Holds back edits by accident; playing goes on", "View", 0);
            break;
        case launch_command:
            info.setInfo("Launch Selection", "Launches the selected clip, Group's Slot or Scene", "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::returnKey, 0);
            // While it is down it must be heard going up, whatever is selected by then.
            info.flags |= juce::ApplicationCommandInfo::wantsKeyUpDownCallbacks;
            break;
        case record_scene_command:
            info.setInfo("Record Scene",
                         "Records into the selected Scene's empty Slots of all armed tracks, or "
                         "ends that",
                         "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::returnKey,
                                    command | juce::ModifierKeys::shiftModifier);
            break;
        case record_below_command:
            info.setInfo("Record into the Next Empty Slot",
                         "Records below the last clip of the selected tracks that are armed",
                         "Edit", 0);
            break;
        case keep_command:
            info.setInfo("Keep What Was Played",
                         "Makes clips of what came in on the armed tracks lately, though it was "
                         "not recorded",
                         "Edit", 0);
            info.addDefaultKeypress('k', command | juce::ModifierKeys::shiftModifier);
            break;
        case stop_all_command:
            info.setInfo("Stop All Clips",
                         "Stops every track's clip on the next boundary; the Transport runs on",
                         "Edit", 0);
            info.addDefaultKeypress('.', command);
            break;
        case all_back_command:
            info.setInfo("All Back to Timeline",
                         "Brings all tracks back from the Grid to their Timeline", "Edit", 0);
            info.addDefaultKeypress('b', command | juce::ModifierKeys::shiftModifier);
            break;
        case record_command:
            info.setInfo("Record", "Writes what the Grid plays, and moves of controls, into the Timeline",
                         "Edit", 0);
            info.addDefaultKeypress('r', command);
            break;
        case punch_command:
            info.setInfo("Punch", "Records only what lies inside the loop range", "Edit", 0);
            info.addDefaultKeypress('p', command | juce::ModifierKeys::shiftModifier);
            break;
        case arm_command:
            info.setInfo("Arm", "Arms the selected tracks for recording, or disarms them", "Edit", 0);
            info.addDefaultKeypress('j', command);
            break;
        case quantize_command:
            info.setInfo("Quantize",
                         "Moves the transients of the clip in the Clip tab to the grid", "Edit", 0);
            info.addDefaultKeypress('u', command);
            break;
        case to_start_command:
            info.setInfo("Go to Start", "Goes to the start of the Timeline", "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::homeKey, 0);
            break;
        case add_place_command:
            info.setInfo("Add Place", "Adds a place to the Timeline at the position", "Edit", 0);
            info.addDefaultKeypress('p', command | juce::ModifierKeys::altModifier);
            break;
        case next_place_command:
            info.setInfo("Go to Next Place",
                         "Goes to the place after the position, on the next boundary while it plays",
                         "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::pageDownKey,
                                    command | juce::ModifierKeys::altModifier);
            break;
        case previous_place_command:
            info.setInfo("Go to Previous Place",
                         "Goes to the place before the position, on the next boundary while it plays",
                         "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::pageUpKey,
                                    command | juce::ModifierKeys::altModifier);
            break;
        case to_end_command:
            info.setInfo("Go to End", "Goes to the end of the last clip of the Timeline", "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::endKey, 0);
            break;
        case loop_command:
            info.setInfo("Loop", "Plays the loop range round and round", "Edit", 0);
            info.addDefaultKeypress('l', command | juce::ModifierKeys::shiftModifier);
            break;
        case loop_selection_command:
            info.setInfo("Loop Range to Selection",
                         "Sets the loop range to the time or the clips selected", "Edit", 0);
            info.addDefaultKeypress('l', command | juce::ModifierKeys::altModifier);
            break;
        case tap_command:
            info.setInfo("Tap Tempo", "Sets the tempo to that of two taps or more", "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::spaceKey,
                                    command | juce::ModifierKeys::altModifier);
            // Or a key that is held would tap by itself.
            info.flags |= juce::ApplicationCommandInfo::wantsKeyUpDownCallbacks;
            break;
        case back_command:
            info.setInfo("Back to Timeline",
                         "Brings the selected tracks back from the Grid to their Timeline", "Edit", 0);
            info.addDefaultKeypress('b', command);
            break;
        case release_command:
            info.setInfo("Release All",
                         "Gives every control taken over by hand back to its Range mapping or its "
                         "automation",
                         "Edit", 0);
            info.addDefaultKeypress('r', command | juce::ModifierKeys::shiftModifier);
            break;
        case lanes_command:
            info.setInfo("Lanes", "Shows the lanes of the selected tracks, or hides them", "Edit", 0);
            info.addDefaultKeypress('a', command | juce::ModifierKeys::shiftModifier);
            break;
        case takes_command:
            info.setInfo("Show Takes", "Shows the takes of the selected tracks, or hides them", "Edit", 0);
            info.addDefaultKeypress('t', command | juce::ModifierKeys::shiftModifier);
            break;
        case next_take_command:
        case previous_take_command: {
            const bool next = id == next_take_command;
            info.setInfo(next ? "Next Take" : "Previous Take",
                         next ? "Puts the take below in place of the selected clip or time"
                              : "Puts the take above in place of the selected clip or time",
                         "Edit", 0);
            if (next) {
                info.addDefaultKeypress(juce::KeyPress::downKey, command);
            } else {
                info.addDefaultKeypress(juce::KeyPress::upKey, command);
            }
            break;
        }
        case delete_unused_takes_command:
            info.setInfo("Delete Unused Takes",
                         "Deletes the takes of the selected tracks of which nothing is used",
                         "Edit", 0);
            break;
        case stop_all_sound_command:
            info.setInfo("Stop All Sound",
                         "Silences everything at once: clips, notes, effects and plugins", "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::spaceKey,
                                    command | juce::ModifierKeys::shiftModifier);
            break;
        case cancel_launches_command:
            info.setInfo("Cancel Pending Launches",
                         "Drops every launch and stop that has not happened yet", "Edit", 0);
            info.addDefaultKeypress('.', command | juce::ModifierKeys::shiftModifier);
            break;
        case next_scene_command:
            info.setInfo("Next Scene", "Selects the Scene below", "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::pageDownKey, command);
            break;
        case previous_scene_command:
            info.setInfo("Previous Scene", "Selects the Scene above", "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::pageUpKey, command);
            break;
        case nudge_back_command:
            info.setInfo("Nudge Clip Back",
                         "Moves what plays on the selected track back by a step of the launch "
                         "quantization",
                         "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::leftKey, command | juce::ModifierKeys::shiftModifier);
            break;
        case nudge_forward_command:
            info.setInfo("Nudge Clip Forward",
                         "Moves what plays on the selected track on by a step of the launch "
                         "quantization",
                         "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::rightKey, command | juce::ModifierKeys::shiftModifier);
            break;
        case duplicate_command:
            info.setInfo("Duplicate",
                         "Duplicates the selected clip, notes, tracks, Scene, devices or CV "
                         "module",
                         "Edit", 0);
            info.addDefaultKeypress('d', command);
            break;
        case select_all_command:
            info.setInfo("Select All", "Selects every clip, or every note of the clip that is open",
                         "Edit", 0);
            info.addDefaultKeypress('a', command);
            break;
        case cut_command:
            info.setInfo("Cut", "Takes the selected clips or notes away, for Paste", "Edit", 0);
            info.addDefaultKeypress('x', command);
            break;
        case split_command:
            info.setInfo("Split",
                         "Cuts the selected clips of the Timeline at the position, or all in a "
                         "time selection at its ends",
                         "Edit", 0);
            info.addDefaultKeypress('k', command);
            break;
        case crossfade_command:
            info.setInfo("Crossfade",
                         "Gives the selected audio clips that touch a crossfade, or a clip and "
                         "the next; takes it away if they have one",
                         "Edit", 0);
            break;
        case reverse_command:
            info.setInfo("Reverse",
                         "Plays the selected audio clips of the Timeline backwards, or forwards "
                         "again",
                         "Edit", 0);
            break;
        case dismiss_gaps_command:
            info.setInfo("Dismiss Dropout Marks",
                         "Takes the marks from the selected clips that say where the audio device "
                         "lost some of a recording",
                         "Edit", 0);
            break;
        case consolidate_command:
            info.setInfo("Consolidate",
                         "Makes one clip that sounds the same of the selected clips of each "
                         "track, or of what is in a time selection",
                         "Edit", 0);
            info.addDefaultKeypress('m', command);
            break;
        case take_tempo_command:
            info.setInfo("Take the Tempo from This Clip",
                         "Writes tempo changes over the length of the selected audio clip of the "
                         "Timeline, so that it plays at its own speed",
                         "Edit", 0);
            break;
        case crop_command:
            info.setInfo("Crop",
                         "Trims the clips in a time selection to it, or a clip to what is "
                         "selected in it",
                         "Edit", 0);
            info.addDefaultKeypress('x', command | juce::ModifierKeys::shiftModifier);
            break;
        case insert_time_command:
            info.setInfo("Insert Time",
                         "Puts as much empty time as is selected before it, on all tracks of the "
                         "Timeline",
                         "Edit", 0);
            info.addDefaultKeypress('i', command);
            break;
        case remove_time_command:
            info.setInfo("Remove Time",
                         "Takes the time selected out of all tracks of the Timeline", "Edit", 0);
            info.addDefaultKeypress('i', command | juce::ModifierKeys::shiftModifier);
            break;
        case automation_follows_command:
            info.setInfo("Automation Follows Clips",
                         "Clips that are moved, copied or duplicated take the automation of their "
                         "track along",
                         "Edit", 0);
            break;
        case copy_command:
            info.setInfo("Copy", "Copies the selected clips, notes, tracks, devices or CV module", "Edit", 0);
            info.addDefaultKeypress('c', command);
            break;
        case paste_command: {
            const std::string what = main_view() != nullptr ? main_view()->edits().pastes() : "";
            info.setInfo("Paste" + juce::String(what.empty() ? "" : " " + what),
                         "Pastes what was copied last", "Edit", 0);
            info.addDefaultKeypress('v', command);
            break;
        }
        case delete_command:
            info.setInfo("Delete",
                         "Deletes the selected clip, notes, tracks, Scene, devices or CV "
                         "module", "Edit", 0);
            info.addDefaultKeypress(juce::KeyPress::deleteKey, 0);
            info.addDefaultKeypress(juce::KeyPress::backspaceKey, 0);
            break;
        case group_command:
            info.setInfo("Group", "Puts the selected tracks into a new Group", "Edit", 0);
            info.addDefaultKeypress('g', command);
            break;
        case ungroup_command:
            info.setInfo("Ungroup", "Removes the selected Group and keeps its tracks", "Edit", 0);
            info.addDefaultKeypress('g', command | juce::ModifierKeys::shiftModifier);
            break;
        default:
            JUCEApplication::getCommandInfo(id, info);
            break;
        }
    }

    bool perform(const InvocationInfo& info) override
    {
        const auto id = static_cast<CommandId>(info.commandID);
        if (app_commands_.run(id) == AppCommands::Done::here) {
            commands_.commandStatusChanged();
            return true;
        }
        if (const auto edit = edit_of(id)) {
            return perform_edit(*edit, info);
        }
        // What saves or replaces the Project counts a number still being typed.
        switch (info.commandID) {
        case new_command:
        case open_command:
        case save_command:
        case save_as_command:
        case export_command:
        case collect_command:
        case remove_unused_command:
            finish_typing();
            break;
        default:
            break;
        }
        switch (info.commandID) {
        case new_command:
            once_kept([this] { start_new(); });
            return true;
        case open_command:
            choose_project_to_open();
            return true;
        case save_command:
            save();
            return true;
        case save_as_command:
            choose_folder_to_save_as();
            return true;
        case export_command:
            show_export();
            return true;
        case collect_command:
            collect_media();
            return true;
        case remove_unused_command:
            show_unused_files();
            return true;
        case tuning_command:
            show_tuning();
            return true;
        case tempo_sync_command:
            show_tempo_sync();
            return true;
        case settings_command:
            show_settings();
            return true;
        case undo_command:
        case redo_command:
            return undo_or_redo(info.commandID == undo_command);
        case history_command:
            show_history();
            return true;
        case tap_command:
            if (info.isKeyDown || info.invocationMethod != InvocationInfo::fromKeyPress) {
                tap(juce::Time::getMillisecondCounterHiRes() / 1000.0);
            }
            return true;
        case report_command:
            show_report("What Evenflow is doing now. Read it, and save it for whoever looks "
                        "for the fault.",
                        "Evenflow report\n" + describe(situation()));
            return true;
        case plugin_windows_command:
            hide_or_show_plugin_windows();
            return true;
        case find_command:
            if (main_view() != nullptr) {
                main_view()->find();
            }
            return true;
        case browser_command:
            if (main_view() != nullptr) {
                main_view()->show_browser(!main_view()->browser_open());
                commands_.commandStatusChanged();
            }
            return true;
        case fill_command:
            if (main_view() != nullptr) {
                main_view()->fill_or_restore();
                commands_.commandStatusChanged();
            }
            return true;
        case scope_command:
            if (main_view() != nullptr) {
                main_view()->open_scope(!main_view()->scope_shows());
                commands_.commandStatusChanged();
            }
            return true;
        case perform_command:
        case build_command:
            if (main_view() != nullptr) {
                main_view()->show_layout(info.commandID == perform_command
                                             ? WindowLayout::perform
                                             : WindowLayout::build);
                commands_.commandStatusChanged();
            }
            return true;
        case timeline_command:
            if (main_view() != nullptr) {
                main_view()->show_timeline(!choices_.timeline);
                commands_.commandStatusChanged();
            }
            return true;
        case show_all_command:
        case show_selection_command:
        case zoom_in_command:
        case zoom_out_command:
            if (main_view() != nullptr) {
                TimelineView& timeline = main_view()->timeline();
                if (info.commandID == show_all_command) {
                    timeline.show_all();
                } else if (info.commandID == show_selection_command) {
                    timeline.show_selection();
                } else {
                    timeline.zoom(info.commandID == zoom_in_command ? 1.5 : 1.0 / 1.5);
                }
            }
            return true;
        case patch_view_command:
            if (main_view() != nullptr) {
                main_view()->switch_patch_view();
                commands_.commandStatusChanged();
            }
            return true;
        case map_controllers_command:
            if (main_view() != nullptr) {
                main_view()->map_controllers(!main_view()->maps_controllers());
                commands_.commandStatusChanged();
            }
            return true;
        case automation_follows_command: {
            AppPreferences changed = preferences_;
            changed.automation_follows_clips = !changed.automation_follows_clips;
            change_preferences(changed);
            return true;
        }
        case add_place_command:
            if (MainView* const view = main_view()) {
                view->add_place();
            }
            return true;
        case back_command:
            if (MainView* const view = main_view()) {
                view->back_to_timeline();
            }
            return true;
        case lanes_command:
        case takes_command:
            if (MainView* const view = main_view()) {
                info.commandID == lanes_command ? view->timeline().switch_lanes()
                                                : view->timeline().switch_takes();
            }
            return true;
        case launch_command:
        case record_scene_command:
        case record_below_command:
        case group_command:
        case ungroup_command:
            return perform_on_grid(info);
        default:
            return JUCEApplication::perform(info);
        }
    }

private:
    // ---- What the commands ask (CommandWindow) ------------------------------

    [[nodiscard]] ProjectSession* session() const override { return session_.get(); }
    [[nodiscard]] ProjectModels* models() const override { return models_.get(); }
    [[nodiscard]] const EditCommands* edits() const override
    {
        return main_view() != nullptr ? &main_view()->edits() : nullptr;
    }
    [[nodiscard]] const FrameChoices& choices() const override { return choices_; }
    [[nodiscard]] const AppPreferences& preferences() const override { return preferences_; }
    [[nodiscard]] bool exporting() const override { return export_ && export_->running(); }
    [[nodiscard]] bool typing() const override { return typing_in() != nullptr; }
    [[nodiscard]] bool browser_shows() const override
    {
        return main_view() != nullptr && main_view()->browser_open();
    }
    [[nodiscard]] bool scope_shows() const override
    {
        return main_view() != nullptr && main_view()->scope_shows();
    }

    // PLG-30. The Grid says if a plugin does not answer.
    void hide_or_show_plugin_windows()
    {
        const std::string message = models_->editors.hide_or_show();
        if (!message.empty() && window_->grid() != nullptr) {
            window_->grid()->show_message(message);
        }
    }

    // The choices of the settings window's general page (UI-10): in use and kept
    // at once, so they hold after a restart.
    void change_preferences(const AppPreferences& preferences)
    {
        preferences_ = preferences;
        use_preferences();
        save_preferences();
    }

    // Hands the session the preferences that apply to the Project it shows. The
    // default launch quantization is only for a new Project.
    void use_preferences()
    {
        session_->set_default_stretch_mode(preferences_.default_stretch_mode);
        session_->set_reference_media_in_place(preferences_.reference_media_in_place);
        session_->set_midi_files(preferences_.midi_files_as_mpe ? engine::MidiFileNotes::mpe
                                                                : engine::MidiFileNotes::plain);
        session_->set_selects_next_scene(preferences_.select_next_scene);
        session_->set_kept_minutes(preferences_.kept_minutes);
        session_->set_from_disk_if_longer_than(preferences_.from_disk_if_longer_than);
        session_->set_automation_follows(preferences_.automation_follows_clips);
        if (main_view() != nullptr) {
            main_view()->follow_choices();
        }
        session_->set_autosave_interval(preferences_.autosave_interval);
    }

    // The sizes of the window (UI-55). A drag changes them many times, so they are written
    // once it rests.
    void keep_choices()
    {
        choices_timer_.start(500, [this] { save_choices(); });
    }
    void save_choices()
    {
        choices_timer_.stopTimer();
        (void)save_frame_choices(path_of(settings_folder()), choices_);
        (void)timeline_views_.save(path_of(settings_folder()));
    }
    // One that has not been saved has no folder of its own to know it by.
    void keep_timeline_look(const TimelineLook& look)
    {
        if (!session_->untitled()) {
            timeline_views_.keep(session_->project().folder(), look);
            keep_choices();
        }
    }

    void save_preferences()
    {
        std::string trouble;
        if (save_app_preferences(app_preferences_file(path_of(settings_folder())), preferences_,
                                 &trouble)) {
            status_.resolve(preferences_problem.kind);
        } else {
            status_.report(preferences_problem, "Could not save the preferences: " + trouble);
        }
    }

    // Collect (PRJ-12): the Project takes in the files it references in place.
    void collect_media()
    {
        report_project_error(session_->grid().collect_media());
    }

    // Starts looking for plugins in the background (PLG-1): the standard
    // folders, with the scanner and the Sandbox next to this executable and
    // the cache with the other settings (PLG-3). What it finds reaches the
    // engine from poll_plugin_scan(), on this thread.
    void start_plugin_scan()
    {
        const auto executable = path_of(
            juce::File::getSpecialLocation(juce::File::currentExecutableFile));
        // The folders are the standard ones and the user's, as the plugins page
        // left them (PLG-1); a settings file that cannot be read means the
        // defaults, and the page says so.
        auto standard = engine::standard_plugin_folders(engine::scan_environment_from_process());
        const auto settings_file = plugin_settings_file(path_of(settings_folder()));
        std::string trouble;
        PluginSettings saved = load_plugin_settings(settings_file, &trouble).value_or(PluginSettings{});
        const auto cache_file = plugin_scan_cache_file(path_of(settings_folder()));
        plugins_ = std::make_unique<PluginManager>(
            engine_.plugins(), PluginManagerSetup{.programs = plugin_programs_beside(executable),
                                        .folders = saved.folders(standard),
                                        .cache_file = cache_file});
        plugin_settings_ = std::make_unique<PluginSettingsModel>(
            *plugins_, PluginSettingsModel::Setup{.standard = std::move(standard),
                                                  .settings = std::move(saved),
                                                  .settings_file = settings_file,
                                                  .cache_file = cache_file,
                                                  .load_trouble = std::move(trouble)});
        // The chain offers the CV outputs and MIDI ports the audio runs on now.
        models_ = std::make_unique<ProjectModels>(
            *session_, engine_, plugins_->catalog(), path_of(settings_folder()),
            [this] { return device_ports_of(audio_.settings()); });
        models_->tempo_sync.show_window = [this] { show_tempo_sync(); };
        models_->tempo_sync.clock_off = [this] { stop_following_clock(); };
        models_->controller_commands = {
            .mappings = &command_mappings_,
            .changed = [this] { keep_command_mappings(); },
            .name = [this](CommandId id) {
                juce::ApplicationCommandInfo info(id);
                getCommandInfo(id, info);
                return info.shortName.toStdString();
            }};
        plugins_->start();
        library_ = std::make_unique<BrowserLibrary>(path_of(settings_folder()));
    }

    void show_plugin_problems()
    {
        std::vector<std::string> problems = plugins_->catalog().problems();
        for (std::string& problem : library_->preset_problems()) {
            problems.push_back(std::move(problem));
        }
        status_.replace(engine::ProblemKind::plugin_scan, problems);
    }
    // The presets that the plugins keep themselves, for the browser (BRW-9).
    void find_plugin_presets()
    {
        PluginPresetService::Setup setup;
        for (const engine::PluginInfo& plugin : plugins_->catalog().plugins()) {
            if (plugin.format == engine::PluginFormat::clap
                && std::ranges::count(setup.clap_files, plugin.file) == 0) {
                setup.clap_files.push_back(plugin.file);
            }
        }
        setup.vst3_folders =
            engine::standard_vst3_preset_folders(engine::scan_environment_from_process());
        setup.options.scanner = plugin_programs_beside(path_of(juce::File::getSpecialLocation(
                                                           juce::File::currentExecutableFile)))
                                    .scanner;
        library_->find_presets(std::move(setup));
    }

    // Takes a finished scan, sets the engine's hosting, and says in the status
    // area what trouble it had. It goes on for the life of the app, since the
    // plugins page can start a rescan at any time; with no scan running a poll
    // is a look at one flag.
    void poll_plugin_scan()
    {
        try {
            if (plugins_->poll()) {
                plugin_settings_->scan_landed();
                show_plugin_problems();
                presets_asked_ = false;
            }
            if (library_->poll()) {
                show_plugin_problems();
            }
            // Not before the browser is wanted: it starts a process for each plugin file.
            if (!presets_asked_ && !plugins_->scanning() && plugins_->catalog().scanned()
                && main_view() != nullptr && main_view()->browser_open()) {
                presets_asked_ = true;
                find_plugin_presets();
            }
        } catch (const std::exception& problem) {
            // A timer callback: nothing may escape into JUCE.
            juce::Logger::writeToLog(juce::String("Plugin scan: ") + problem.what());
        }
    }

    // The settings window (UI-10), made on first use. Space still plays and
    // stops from it: the window passes the keys it does not use to the same key
    // mappings as the main window.
    void show_settings()
    {
        try {
            if (settings_window_ == nullptr) {
                update_midi_ports();
                settings_window_ = std::make_unique<SettingsWindow>(
                    "Settings", *window_, *commands_.getKeyMappings(), audio_settings_page(),
                    std::make_unique<MidiPortSettingsPage>(*midi_ports_),
                    std::make_unique<PluginSettingsPage>(*plugin_settings_),
                    std::make_unique<GeneralSettingsPage>(
                        preferences_,
                        [this](AppPreferences chosen) {
                            chosen.kept_minutes = preferences_.kept_minutes; // of the audio page
                            change_preferences(chosen);
                        }),
                    [this] { update_midi_ports(); });
                settings_window_->on_closed = [this] { settings_window_->page().hidden(); };
            }
            settings_window_->bring_forward();
        } catch (const std::exception& problem) {
            juce::Logger::writeToLog(juce::String("Settings: ") + problem.what());
        }
    }

    [[nodiscard]] std::unique_ptr<AudioSettingsPage> audio_settings_page()
    {
        auto page = audio_.make_settings_page();
        page->show_kept(preferences_.kept_minutes,
                        [this](int minutes) { return session_->kept().bytes(minutes); });
        page->on_kept_minutes = [this](int minutes) {
            AppPreferences changed = preferences_;
            changed.kept_minutes = minutes;
            change_preferences(changed);
        };
        return page;
    }

    // The MIDI page lists the ports the audio settings name (SYNC-3, SYNC-4).
    void update_midi_ports()
    {
        midi_ports_->set_ports(audio_.settings().midi_inputs, audio_.settings().midi_outputs);
    }

    // Does what the buttons of controllers ask for (MAP-9).
    void follow_presses()
    {
        session_->grid().follow_pads();
        const auto presses = engine_.controllers().take_presses();
        const auto is_on = [this](CommandId id) {
            return app_commands_.state(id).on.value_or(false);
        };
        OpenProjectModels* const open = models_->opened();
        answers_.send(
            session_->project(), session_->grid(), command_mappings_, is_on,
            [open](const engine::SwitchTarget& target) {
                return open != nullptr && open->switches.is_on(target);
            },
            midi_ports_->settings());
        if (open != nullptr) {
            tell(open->switches.follow(presses));
        }
        for (const CommandMappings::Run& run : command_mappings_.runs(presses, is_on)) {
            GridView* const grid = window_ != nullptr ? window_->grid() : nullptr;
            if (run.command == tap_command) {
                tap(run.seconds); // not when this came to it
            } else if (run.command != launch_command) {
                (void)commands_.invokeDirectly(run.command, false);
            } else if (grid != nullptr && !run.down) {
                grid->release_launch();
            } else if (grid != nullptr && !(export_ && export_->running())) {
                grid->press_launch_selected();
            }
        }
    }

    void tap(double seconds)
    {
        tell(session_->tap_tempo(seconds));
    }
    // In the status bar, if there is something to say.
    void tell(const std::string& message)
    {
        if (GridView* const grid = window_ != nullptr ? window_->grid() : nullptr;
            grid != nullptr && !message.empty()) {
            grid->show_message(message);
        }
    }

    void keep_command_mappings()
    {
        audio_.set_control_triggers(command_mappings_.triggers());
        std::string trouble;
        if (save_command_mappings(command_mappings_file(path_of(settings_folder())),
                                  command_mappings_, &trouble)) {
            status_.resolve(controllers_problem.kind);
        } else {
            status_.report(controllers_problem,
                           "The mappings of controllers could not be kept: " + trouble);
        }
    }

    void load_command_mappings_file()
    {
        std::string trouble;
        const auto file = command_mappings_file(path_of(settings_folder()));
        command_mappings_ =
            load_command_mappings(file, &trouble).value_or(CommandMappings{});
        if (!trouble.empty()) {
            status_.report(controllers_problem,
                           "The mappings of controllers could not be read: " + trouble);
        }
        audio_.set_control_triggers(command_mappings_.triggers());
    }

    // Reads what the user chose for each MIDI port (SYNC-3, SYNC-4) and hands
    // the audio the choices it uses, now and whenever the page changes them.
    void load_midi_ports()
    {
        const auto file = midi_port_settings_file(path_of(settings_folder()));
        std::string trouble;
        MidiPortSettings saved =
            load_midi_port_settings(file, &trouble).value_or(MidiPortSettings{});
        midi_ports_ = std::make_unique<MidiPortSettingsModel>(MidiPortSettingsModel::Setup{
            .settings = std::move(saved),
            .settings_file = file,
            .load_trouble = std::move(trouble),
            .changed = [this] { audio_.set_midi_port_settings(midi_ports_->settings()); }});
        audio_.set_midi_port_settings(midi_ports_->settings());
        load_command_mappings_file();
    }

    // The history list (PRJ-32), in a window of its own, made on first use. A
    // jump changes what Undo and Redo are called, so the menu is told.
    // What a report says of the app (UI-39, UI-40).
    Situation situation()
    {
        Situation now;
        now.version = std::string(engine::version());
        now.commit = std::string(built_from());
        now.system = system_;
        now.audio = audio_.status_line().toStdString();
        if (const auto* const display =
                juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
            const auto size = display->logicalBounds.toNearestInt();
            now.display = std::to_string(size.getWidth()) + " x "
                          + std::to_string(size.getHeight()) + ", scale "
                          + juce::String(display->scale, 2).toStdString()
                          + ", X11, drawn without the graphics card";
        }
        now.cpu_load = engine_.performance().cpu_load();
        now.dropouts = engine_.performance().dropouts();
        if (session_ != nullptr && plugins_ != nullptr) {
            now.plugins = plugins_of(session_->project(), plugins_->catalog());
            now.actions = last_actions(session_->history());
        }
        now.problems = status_.entries();
        return now;
    }

    // Keeps what a crash would report up to date: each second, and as soon as a step is
    // done or taken back, so that the last one is in it.
    void keep_crash_state() { set_crash_state(describe(situation())); }
    void follow_actions()
    {
        const auto now = std::pair{session_->history().size(), session_->history().position()};
        if (std::exchange(actions_seen_, now) != now) {
            keep_crash_state();
        }
    }

    // Offers the report of the crash that ended Evenflow last time, once (UI-39).
    void offer_crash_report()
    {
        reports_.drop_old();
        const auto report = reports_.waiting();
        if (!report) {
            return;
        }
        const juce::String text = juce::File(report->string()).loadFileAsString();
        show_report("Evenflow crashed when it last ran. This report says where. Read it, and "
                    "save it for whoever looks for the cause; nothing is sent by itself.",
                    with_places(text.toStdString(),
                                path_of(juce::File::getSpecialLocation(
                                    juce::File::currentExecutableFile))));
        report_window_->on_closed = [this] { reports_.dealt_with(); };
    }

    void show_report(const juce::String& heading, std::string report)
    {
        report_window_.reset(); // the one before is of another time
        report_window_ = std::make_unique<ReportWindow>("Report", *window_,
                                                        *commands_.getKeyMappings(), heading,
                                                        std::move(report));
        report_window_->bring_forward();
    }

    void show_export()
    {
        if (!session_ || models_->opened() == nullptr) {
            return;
        }
        if (!export_) {
            export_ = std::make_unique<ExportModel>(*session_, engine_,
                                                    path_of(settings_folder()) / "export.conf");
        }
        ExportModel::Selected selected;
        if (const auto& time = models_->opened()->timeline_editor.time()) {
            selected.time = std::pair{time->from, time->to};
            selected.tracks = time->tracks;
        } else {
            selected.tracks = session_->grid().selected_track_ids();
        }
        export_->begin(std::move(selected));
        if (!export_window_) {
            export_window_ = std::make_unique<ExportWindow>("Export", *window_,
                                                            *commands_.getKeyMappings(), *export_);
            export_window_->may_close = [this] { return export_window_->page().may_close(); };
        }
        export_window_->page().begin();
        export_window_->bring_forward();
    }

    void show_history()
    {
        try {
            if (!session_) {
                return;
            }
            if (history_window_ == nullptr) {
                history_model_ = std::make_unique<HistoryModel>(*session_);
                history_window_ = std::make_unique<HistoryWindow>(
                    "History", *window_, *commands_.getKeyMappings(), *history_model_,
                    [this] { commands_.commandStatusChanged(); });
            }
            history_window_->bring_forward();
        } catch (const std::exception& problem) {
            juce::Logger::writeToLog(juce::String("History: ") + problem.what());
        }
    }

    // Tunings (SCL-3).
    void show_tuning()
    {
        if (tuning_window_ == nullptr) {
            tuning_window_ = std::make_unique<TuningWindow>(
                "Tuning", *window_, *commands_.getKeyMappings(), models_->tunings);
        } else {
            tuning_window_->page().look();
        }
        tuning_window_->bring_forward();
    }

    // Tempo sync (SYNC-19).
    void show_tempo_sync()
    {
        if (tempo_sync_window_ == nullptr) {
            tempo_sync_window_ = std::make_unique<TempoSyncWindow>(
                "Tempo sync", *window_, *commands_.getKeyMappings(), models_->tempo_sync);
        }
        tempo_sync_window_->bring_forward();
    }
    // Of a MIDI input or of the CV inputs, in the settings (SYNC-23).
    void stop_following_clock()
    {
        const auto rows = midi_ports_->rows();
        const auto source = std::ranges::find_if(rows, [](const MidiPortSettingsModel::Row& row) {
            return row.direction == PortDirection::input && row.choice.sync;
        }); // the only one
        if (source != rows.end()) {
            (void)midi_ports_->set_sync(static_cast<std::size_t>(source - rows.begin()), false);
        }
        audio_.stop_following_clock();
    }

    // Remove unused files (PRJ-51).
    void show_unused_files()
    {
        if (unused_files_window_ == nullptr) {
            unused_files_window_ = std::make_unique<UnusedFilesWindow>(
                "Remove unused files", *window_, *commands_.getKeyMappings(),
                UnusedFilesModel(
                    *models_,
                    [](const std::filesystem::path& file) { return file_of(file).moveToTrash(); }));
        } else {
            unused_files_window_->page().look();
        }
        unused_files_window_->bring_forward();
    }

    // Undo and Redo (PRJ-30). While a text field is being typed in they are
    // the field's own, as its keys are; otherwise the Project's, handed to the
    // engine by the session. The views follow the restored Project on their
    // own timers.
    bool undo_or_redo(bool undo)
    {
        if (auto* editor = dynamic_cast<juce::TextEditor*>(
                juce::Component::getCurrentlyFocusedComponent())) {
            if (undo) {
                editor->undo();
            } else {
                editor->redo();
            }
            return true;
        }
        if (!session_) {
            return false;
        }
        try {
            if (undo) {
                (void)session_->undo();
            } else {
                (void)session_->redo();
            }
        } catch (const std::exception& problem) {
            // A command callback: nothing may escape into JUCE.
            juce::Logger::writeToLog(juce::String("Undo: ") + problem.what());
        }
        commands_.commandStatusChanged();
        return true;
    }

    MainView* main_view() const { return window_ != nullptr ? window_->view() : nullptr; }
    static juce::TextEditor* typing_in()
    {
        return dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent());
    }

    // Copy, Cut and Paste are the text field's own while one is typed in.
    bool perform_edit(Edit edit, const InvocationInfo& info)
    {
        const bool of_text = edit == Edit::copy || edit == Edit::cut || edit == Edit::paste;
        if (juce::TextEditor* const editor = of_text ? typing_in() : nullptr) {
            edit == Edit::copy  ? editor->copyToClipboard()
            : edit == Edit::cut ? editor->cutToClipboard()
                                : editor->pasteFromClipboard();
            return true;
        }
        if (main_view() == nullptr) {
            return false;
        }
        if ((edit == Edit::remove || edit == Edit::duplicate)
            && info.invocationMethod == InvocationInfo::fromKeyPress
            && main_view()->keys_on_clip_settings()) {
            return true; // the keys are for its settings, not for the clip
        }
        if (!main_view()->edits().perform(edit)) {
            return perform_on_grid(info);
        }
        if (of_text) {
            commands_.commandStatusChanged();
        }
        return true;
    }

    // Delete, Duplicate, Group, Ungroup and Launch on the Grid's selection. From the keyboard
    // they apply only while the Grid has the focus, so Delete pressed with a
    // slider or the transport focused never removes a track.
    bool perform_on_grid(const InvocationInfo& info)
    {
        GridView* grid = window_ != nullptr ? window_->grid() : nullptr;
        if (grid == nullptr) {
            return false;
        }
        if (info.commandID == launch_command && !info.isKeyDown
            && info.invocationMethod == InvocationInfo::fromKeyPress) {
            grid->release_launch();
            return true;
        }
        if (info.invocationMethod == InvocationInfo::fromKeyPress) {
            auto* focused = juce::Component::getCurrentlyFocusedComponent();
            if (focused == nullptr || (focused != grid && !grid->isParentOf(focused))) {
                return true; // the key is not for the Grid, and there is nothing to do
            }
        }
        switch (info.commandID) {
        case launch_command:
            if (info.invocationMethod == InvocationInfo::fromKeyPress) {
                grid->press_launch_selected();
            } else {
                grid->launch_selected();
            }
            break;
        case record_scene_command:
            grid->record_selected_scene();
            break;
        case record_below_command:
            grid->record_below();
            break;
        case duplicate_command:
            grid->duplicate_selected();
            break;
        case group_command:
            grid->group_selected();
            break;
        case ungroup_command:
            grid->ungroup_selected();
            break;
        default:
            grid->delete_selected();
            break;
        }
        return true;
    }

    // What the guard asks the user, and where it reports a failed save.
    UnsavedChangesGuard::Prompts prompts()
    {
        return {
            .ask =
                [](const std::string& title, std::function<void(UnsavedChangesGuard::Answer)> reply) {
                    using Answer = UnsavedChangesGuard::Answer;
                    const auto options =
                        juce::MessageBoxOptions()
                            .withIconType(juce::MessageBoxIconType::QuestionIcon)
                            .withTitle("Save changes?")
                            .withMessage("The Project \"" + utf8(title)
                                         + "\" has changes that are not saved.")
                            .withButton("Save", 1)
                            .withButton("Don't save", 2)
                            .withButton("Cancel", 0);
                    juce::AlertWindow::showAsync(options, [reply](int choice) {
                        reply(choice == 1   ? Answer::save
                              : choice == 2 ? Answer::discard
                                            : Answer::cancel);
                    });
                },
            .choose_folder =
                [this](std::function<void(std::optional<std::filesystem::path>)> reply) {
                    choose_folder(std::move(reply));
                },
            .report_error = [this](const std::string& message) { report_project_error(message); },
            .confirm_overwrite =
                [](const std::string& title, int from_version,
                   std::function<void(bool)> reply) {
                    const auto options =
                        juce::MessageBoxOptions()
                            .withIconType(juce::MessageBoxIconType::QuestionIcon)
                            .withTitle("Save over the older document?")
                            .withMessage("The Project \"" + utf8(title)
                                         + "\" was saved by an older version of Evenflow "
                                           "(document version " + juce::String(from_version)
                                         + "). Saving writes it in the current format, which "
                                           "that older version cannot open. Use Save As to "
                                           "keep the original.")
                            .withButton("Save", 1)
                            .withButton("Cancel", 0);
                    juce::AlertWindow::showAsync(options, [reply](int choice) { reply(choice == 1); });
                },
            .confirm_loss =
                [](double seconds, std::function<void(bool)> reply) {
                    const auto minutes = static_cast<int>(std::ceil(seconds / 60.0));
                    const juce::String length =
                        seconds < 60.0 ? juce::String(std::ceil(seconds), 0) + " seconds"
                                       : juce::String(minutes) + " minutes";
                    const auto options =
                        juce::MessageBoxOptions()
                            .withIconType(juce::MessageBoxIconType::QuestionIcon)
                            .withTitle("Delete the recordings?")
                            .withMessage("This Project was never saved: " + length
                                         + " of recordings are deleted with it.")
                            .withButton("Cancel", 0) // the first has the keys
                            .withButton("Delete them", 1);
                    juce::AlertWindow::showAsync(options, [reply](int choice) { reply(choice == 1); });
                },
        };
    }

    // Says in the status why a Project could not be saved or opened, or that
    // it is no longer a problem, if `message` is empty (UI-22).
    void report_project_error(const std::string& message)
    {
        const engine::Problem problem{engine::ProblemKind::project_file, 0, 0};
        if (message.empty()) {
            status_.resolve(problem.kind);
        } else {
            status_.report(problem, message);
        }
    }

    // Where the choosers start: beside the open Project, or in Documents.
    juce::File start_folder() const
    {
        if (session_->untitled()) {
            return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
        }
        return file_of(session_->project().folder()).getParentDirectory();
    }

    // Until its first Save As, a new Project keeps the media it imports (AUD-2) and records in
    // a folder that a crash leaves (REC-28).
    static UnsavedProjects unsaved_projects()
    {
        return UnsavedProjects(path_of(settings_folder().getChildFile("Unsaved")));
    }

    // Whether no other Evenflow has that folder, which this one then has until it ends.
    [[nodiscard]] bool claim(const std::filesystem::path& folder)
    {
        const juce::String name = file_of(folder).getFullPathName();
        if (claims_.contains(name)) {
            return true;
        }
        auto lock = std::make_unique<juce::InterProcessLock>("evenflow-unsaved-"
                                                             + juce::String::toHexString(name.hashCode64()));
        if (!lock->enter(0)) {
            return false;
        }
        claims_[name] = std::move(lock);
        return true;
    }

    [[nodiscard]] juce::File make_scratch_folder()
    {
        try {
            return file_of(
                unsaved_projects().make([this](const auto& folder) { return claim(folder); }));
        } catch (const std::exception&) {
            // The settings folder cannot be written: better there than nowhere.
            const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                          .getNonexistentChildFile("Evenflow Project", "", false);
            (void)folder.createDirectory();
            return folder;
        }
    }

    // Offers the Project that was never saved when Evenflow last ended, if there is one
    // (REC-28). "Not now" leaves it, for the next start.
    void offer_unsaved_project()
    {
        const std::vector<std::filesystem::path> left = unsaved_projects().left_over(
            [this](const auto& folder) {
                return folder != path_of(scratch_folder_) && claim(folder);
            });
        if (left.empty()) {
            return;
        }
        const auto options =
            juce::MessageBoxOptions()
                .withIconType(juce::MessageBoxIconType::QuestionIcon)
                .withTitle("Restore the unsaved Project?")
                .withMessage("Evenflow ended before a Project with recordings was saved. They are "
                             "still there.")
                .withButton("Restore", 1)
                .withButton("Not now", 0);
        juce::AlertWindow::showAsync(options, [this, folder = left.front()](int choice) {
            if (choice == 1) {
                once_kept([this, folder] { open_unsaved(folder); });
            }
        });
    }

    void open_unsaved(const std::filesystem::path& folder)
    {
        window_->hide_project();
        std::string error;
        try {
            session_->open_unsaved(folder);
            (void)std::exchange(scratch_folder_, file_of(folder)).deleteRecursively();
        } catch (const std::exception& problem) {
            error = std::string("Could not open the Project: ") + problem.what();
        }
        window_->show_project();
        report_project_error(error);
    }

    [[nodiscard]] static RecentProjects recent_projects()
    {
        return RecentProjects(path_of(settings_folder()));
    }
    // What a new Project starts as a copy of (PRJ-58).
    [[nodiscard]] static std::filesystem::path template_folder()
    {
        return path_of(settings_folder().getChildFile("Template"));
    }
    [[nodiscard]] static bool has_template()
    {
        std::error_code ignored;
        return std::filesystem::exists(
            template_folder() / std::string(engine::project_document_name), ignored);
    }

    // Open Recent and Template in the menu File.
    void add_open_items(juce::PopupMenu& menu)
    {
        juce::PopupMenu recent;
        for (const RecentProjects::Entry& each : recent_projects().all()) {
            recent.addItem(utf8(each.text), [this, folder = file_of(each.folder)] {
                once_kept([this, folder] { open(folder); });
            });
        }
        const bool any = recent.getNumItems() > 0;
        if (any) {
            recent.addSeparator();
            recent.addItem("Clear the List", [] { recent_projects().forget_all(); });
        }
        menu.addSubMenu("Open Recent", recent, any);

        juce::PopupMenu all;
        all.addItem("Save as Template", [this] { save_template(); });
        all.addItem("Forget the Template", has_template(), false, [this] {
            std::error_code trouble;
            std::filesystem::remove_all(template_folder(), trouble);
            report_project_error(trouble ? "The template could not be removed: " + trouble.message()
                                         : std::string());
        });
        menu.addSubMenu("Template", all);
    }

    void save_template()
    {
        std::string error;
        try {
            session_->save_template(template_folder());
        } catch (const std::exception& problem) {
            error = std::string("The template could not be saved: ") + problem.what();
        }
        report_project_error(error);
    }

    // File > New, once nothing of the open Project can be lost.
    void start_new()
    {
        window_->hide_project();
        std::string error;
        try {
            const juce::File folder = make_scratch_folder();
            bool started = false;
            if (has_template()) {
                try {
                    session_->start_from(template_folder(), path_of(folder));
                    started = true;
                } catch (const std::exception& problem) {
                    error = std::string("The template could not be opened: ") + problem.what();
                }
            }
            if (!started) {
                session_->start_new(path_of(folder), preferences_.default_launch_quantization);
            }
            // The last one's media are of a Project given up, or saved elsewhere.
            (void)std::exchange(scratch_folder_, folder).deleteRecursively();
        } catch (const std::exception& problem) {
            error = std::string("Could not start a new Project: ") + problem.what();
        }
        window_->show_project();
        report_project_error(error);
    }

    void choose_project_to_open()
    {
        chooser_ = std::make_unique<juce::FileChooser>("Open a Project folder", start_folder(),
                                                       "project.json");
        chooser_->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles |
                juce::FileBrowserComponent::canSelectDirectories,
            [this](const juce::FileChooser& chooser) {
                const juce::File chosen = chooser.getResult();
                if (chosen == juce::File{}) {
                    return;
                }
                // The folder, or its project.json. The Project being replaced
                // may have changes: ask only now that something will replace it.
                const juce::File folder = chosen.isDirectory() ? chosen : chosen.getParentDirectory();
                once_kept([this, folder] { open(folder); });
            });
    }

    // Once a second: snapshots on this thread, writes on a background one.
    void timerCallback() override
    {
        session_->poll_autosave();
        keep_crash_state();
    }

    // A Project with a recovery copy newer than its saved document asks first
    // (PRJ-21): restore the copy, open the saved version, or both.
    void open(const juce::File& folder)
    {
        if (!ProjectSession::has_recovery(path_of(folder))) {
            open_with(folder, false);
            return;
        }
        const auto options =
            juce::MessageBoxOptions()
                .withIconType(juce::MessageBoxIconType::QuestionIcon)
                .withTitle("Recover unsaved changes?")
                .withMessage("Evenflow found a recovery copy of this Project that is newer "
                             "than the last save. Restore it, open the saved version, or open "
                             "the saved version and show the recovery folder?")
                .withButton("Restore", 1)
                .withButton("Open saved", 2)
                .withButton("Show both", 3)
                .withButton("Cancel", 0);
        juce::AlertWindow::showAsync(options, [this, folder](int choice) {
            if (choice == 1) {
                open_with(folder, true);
            } else if (choice == 2 || choice == 3) {
                open_with(folder, false);
                if (choice == 3) {
                    // The copy is a Project document: shown beside the saved one.
                    folder.getChildFile("autosave").revealToUser();
                }
            }
        });
    }

    void open_with(const juce::File& folder, bool recovered)
    {
        window_->hide_project();
        std::string error;
        try {
            if (recovered) {
                session_->open_recovered(path_of(folder));
            } else {
                session_->open(path_of(folder));
            }
            recent_projects().opened(path_of(folder));
        } catch (const std::exception& problem) {
            error = std::string("Could not open the Project: ") + problem.what();
            if (!folder.isDirectory()) {
                recent_projects().forget(path_of(folder));
            }
        }
        // The opened Project, or, if it could not be opened, the one before.
        window_->show_project();
        report_project_error(error);
    }

    void save()
    {
        if (session_->untitled()) {
            choose_folder_to_save_as();
            return;
        }
        // Asks first if the Project was migrated from an older document
        // (PRJ-2); a failure is reported through the guard's prompts.
        (void)guard_->save([this](bool saved) {
            if (saved) {
                report_project_error({});
            }
        });
    }

    // Asks for the new Project folder; replies with it, or nothing if the user
    // cancels. Has its own chooser, because a Save As that follows Open's
    // question starts inside the open chooser's callback.
    void choose_folder(std::function<void(std::optional<std::filesystem::path>)> reply)
    {
        // A new chooser replaces one still open, which then never answers: tell
        // whoever waits for it (the question that quitting asks, perhaps, which
        // would otherwise wait for ever) that nothing was chosen.
        if (const auto waiting = std::exchange(folder_reply_, nullptr)) {
            waiting(std::nullopt);
        }
        folder_reply_ = std::move(reply);
        save_chooser_ = std::make_unique<juce::FileChooser>(
            "Save the Project as a new folder", start_folder().getChildFile("New Project"));
        save_chooser_->launchAsync(
            juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [this](const juce::FileChooser& chooser) {
                const auto answer = std::exchange(folder_reply_, nullptr);
                const juce::File chosen = chooser.getResult();
                if (!answer) {
                    return;
                }
                if (chosen == juce::File{}) {
                    answer(std::nullopt);
                } else {
                    answer(path_of(chosen));
                }
            });
    }

    void choose_folder_to_save_as()
    {
        const bool asks = guard_->save_as([this](bool saved) {
            if (!saved) {
                return;
            }
            if (main_view() != nullptr) {
                keep_timeline_look(main_view()->timeline().look());
            }
            window_->show_title();
            recent_projects().opened(session_->project().folder());
            report_project_error({});
        });
        if (!asks) {
            show_saving();
        }
    }

    // Runs `proceed` once nothing of the open Project can be lost, and not while it is saved.
    void once_kept(std::function<void()> proceed)
    {
        if (!guard_->request(std::move(proceed))) {
            show_saving();
        }
    }

    // While Save As copies files (PRJ-52): how far it is.
    void show_saving()
    {
        const auto done = guard_->saving();
        if (done && main_view() != nullptr) {
            main_view()->show_recorded(
                {.message = "The Project is being saved: " + std::to_string(std::lround(*done * 100.0))
                            + " %"});
        }
    }
    void follow_saving()
    {
        const bool saved = guard_->saving().has_value();
        guard_->poll();
        if (guard_->saving()) {
            show_saving();
        } else if (saved && !session_->untitled() && main_view() != nullptr) {
            main_view()->show_recorded({.message = "The Project is saved"});
        }
    }

    // Calls a function now and then on the message thread.
    class PollTimer final : private juce::Timer {
    public:
        [[nodiscard]] bool running() const { return isTimerRunning(); }
        void start(int milliseconds, std::function<void()> tick)
        {
            tick_ = std::move(tick);
            startTimer(milliseconds);
        }
        using juce::Timer::stopTimer;

    private:
        void timerCallback() override { tick_(); }
        std::function<void()> tick_;
    };
    static constexpr int upkeep_milliseconds = 100;
    static constexpr int edits_milliseconds = 30;
    static constexpr engine::Problem preferences_problem{engine::ProblemKind::preferences, 0, 0};
    static constexpr engine::Problem controllers_problem{engine::ProblemKind::preferences, 1, 0};

    // Before everything that shows, which uses it.
    AppLookAndFeel look_;
    std::unique_ptr<FocusMark> focus_mark_;
    std::unique_ptr<FocusKeeper> focus_keeper_;
    std::unique_ptr<QueuedInput> queued_input_;
    juce::File scratch_folder_;
    std::map<juce::String, std::unique_ptr<juce::InterProcessLock>> claims_; // by claim()
    // Set once the user has answered the question that quitting asks.
    bool quit_confirmed_ = false;
    // Declared before the audio, so it outlives the audio thread's callbacks.
    engine::Engine engine_;
    // What the status bar shows, kept for the life of the app (UI-22).
    StatusModel status_;
    std::unique_ptr<ProjectSession> session_;
    AppPreferences preferences_;
    FrameChoices choices_; // of the window
    AppCommands app_commands_{engine_, *this};
    TimelineViews timeline_views_;
    std::unique_ptr<UnsavedChangesGuard> guard_;
    // The scan for plugins and the chain area's model, which refer to the
    // session and the engine.
    std::unique_ptr<PluginManager> plugins_;
    std::unique_ptr<PluginSettingsModel> plugin_settings_;
    std::unique_ptr<MidiPortSettingsModel> midi_ports_;
    CommandMappings command_mappings_;
    ControllerAnswers answers_{engine_};
    std::unique_ptr<ProjectModels> models_;
    std::unique_ptr<BrowserLibrary> library_;
    bool presets_asked_ = false; // since the last scan
    // Polls the plugin scan and does the engine's and the status's upkeep.
    PollTimer upkeep_timer_;
    // Hands the engine the last of a drag (ProjectEditor::poll()).
    PollTimer edits_timer_;
    PollTimer choices_timer_;
    std::unique_ptr<Upkeep> upkeep_;
    AudioController audio_{engine_, status_, application_name.toStdString()};
    juce::ApplicationCommandManager commands_;
    std::unique_ptr<MenuBar> menu_;
    std::unique_ptr<MainWindow> window_;
    std::unique_ptr<SettingsWindow> settings_window_;
    std::unique_ptr<HistoryModel> history_model_;
    std::unique_ptr<HistoryWindow> history_window_;
    std::unique_ptr<UnusedFilesWindow> unused_files_window_;
    std::unique_ptr<TuningWindow> tuning_window_;
    std::unique_ptr<TempoSyncWindow> tempo_sync_window_;
    const CrashReports reports_{path_of(settings_folder()) / "reports"};
    const std::string system_ = system_text();
    // How many steps there were and where in them it stood, when last looked at.
    std::pair<std::size_t, std::size_t> actions_seen_{};
    std::unique_ptr<ReportWindow> report_window_;
    std::unique_ptr<ExportModel> export_;
    std::unique_ptr<ExportWindow> export_window_;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::unique_ptr<juce::FileChooser> save_chooser_;
#ifdef EVENFLOW_HAS_WINDOW_PROBE
    std::unique_ptr<WindowProbe> probe_;
    std::unique_ptr<juce::Component> parts_sheet_;
#endif
    // Who waits for save_chooser_'s folder; empty when nobody does.
    std::function<void(std::optional<std::filesystem::path>)> folder_reply_;
};

} // namespace
} // namespace evenflow::app

// JUCE's macro expands to a main() that casts argv in a way clang flags.
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wcast-qual")
START_JUCE_APPLICATION(evenflow::app::Application)
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
