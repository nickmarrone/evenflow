// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/project_session.hpp>

#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/project_file.hpp>

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace evenflow::app {

ProjectSession::ProjectSession(engine::Engine& engine, std::filesystem::path scratch_folder,
                               engine::MediaServices services, Clock clock,
                               engine::LaunchQuantization launch_quantization)
    : engine_(engine),
      services_(std::move(services)),
      clock_(clock ? std::move(clock) : Clock([] { return engine::Autosaver::Time::clock::now(); })),
      autosaver_(autosave_worker_, clock_())
{
    show_new(std::move(scratch_folder), launch_quantization);
}

ProjectSession::~ProjectSession() = default;

void ProjectSession::show_new(std::filesystem::path scratch_folder,
                              engine::LaunchQuantization launch_quantization)
{
    auto project = std::make_unique<engine::Project>(std::move(scratch_folder),
                                                     engine::Project::default_scene_count,
                                                     services_);
    (void)project->add_audio_track("Audio 1");
    project->set_launch_quantization(launch_quantization);
    show(std::move(project));
    saved_document_ = engine::project_document(*project_);
    history().mark_saved();
}

void ProjectSession::start_new(std::filesystem::path scratch_folder,
                               engine::LaunchQuantization launch_quantization)
{
    autosaver_.unwatch();
    stop_and_rewind();
    recovered_ = false;
    migrated_from_.reset();
    untitled_ = true;
    saved_at_.reset();
    show_new(std::move(scratch_folder), launch_quantization);
}

std::string ProjectSession::title() const
{
    if (untitled_) {
        return "Untitled";
    }
    return engine::utf8(project_->folder().filename());
}

bool ProjectSession::has_unsaved_changes() const
{
    return recovered_ || engine::project_document(*project_) != saved_document_
           || editor_->history().plugins_unsaved();
}

void ProjectSession::save()
{
    if (untitled_) {
        throw std::logic_error("an untitled Project is saved with Save As");
    }
    // The plugins' state first, with the document; a recovered Project's state
    // that the plugins could not give is carried from its recovery copy.
    // With what is being recorded, which goes on (REC-36).
    const std::optional<engine::Project> so_far = recorder_->project_so_far();
    engine::save_project(so_far ? *so_far : *project_, {}, plugin_states_to_save());
    recovered_ = false;
    engine_.plugins().set_state_folders(state_folders());
    migrated_from_.reset();
    saved_document_ = engine::project_document(*project_);
    history().mark_saved();
    autosaver_.saved(saved_document_, clock_(), history().plugin_revision());
    saved_at_ = clock_();
}

void ProjectSession::save_as(const std::filesystem::path& folder)
{
    recorder_->finish(); // its files are to move too
    engine::save_project_as(*project_, folder, {}, plugin_states_to_save());
    recovered_ = false;
    engine_.plugins().set_state_folders(state_folders());
    migrated_from_.reset();
    saved_document_ = engine::project_document(*project_);
    history().mark_saved();
    untitled_ = false;
    saved_at_ = clock_();
    watch_for_autosave();
}

std::optional<std::chrono::seconds> ProjectSession::saved_ago() const
{
    if (!saved_at_) {
        return std::nullopt;
    }
    return std::chrono::duration_cast<std::chrono::seconds>(clock_() - *saved_at_);
}

// The file has a clock of its own, so its age is taken with that.
void ProjectSession::note_when_saved()
{
    saved_at_.reset();
    std::error_code trouble;
    const auto written =
        std::filesystem::last_write_time(project_->folder() / engine::project_document_name, trouble);
    if (!trouble) {
        const auto age = std::filesystem::file_time_type::clock::now() - written;
        saved_at_ = clock_()
                    - std::chrono::duration_cast<engine::Autosaver::Time::duration>(age);
    }
}

bool ProjectSession::has_recovery(const std::filesystem::path& folder)
{
    return engine::recovery_available(folder);
}

void ProjectSession::give_up_changes()
{
    autosaver_.given_up(clock_());
}

void ProjectSession::open(const std::filesystem::path& folder)
{
    // Read first, so a Project that cannot be opened changes nothing.
    auto opened = engine::open_project_migrating(folder, services_);
    install(std::make_unique<engine::Project>(std::move(opened.project)), false);
    migrated_from_ = opened.migrated_from;
    saved_document_ = engine::project_document(*project_);
    history().mark_saved();
}

void ProjectSession::open_recovered(const std::filesystem::path& folder)
{
    install(std::make_unique<engine::Project>(engine::read_recovery(folder, services_)), true);
    // Unsaved until saved (PRJ-22): measured from the saved document, or from
    // nothing if there is none.
    std::ifstream saved(folder / engine::project_document_name, std::ios::binary);
    saved_document_.assign(std::istreambuf_iterator<char>(saved), std::istreambuf_iterator<char>());
    // A save writes over the saved document, not the recovery copy: if that is
    // an older one, the first save asks (PRJ-2).
    migrated_from_ = engine::older_schema_version(saved_document_);
}

// Stop, then return to the start (TR-2), so nothing of the old Project plays on
// in the new one.
void ProjectSession::stop_and_rewind()
{
    (void)engine_.transport().stop();
    (void)engine_.transport().stop();
}

void ProjectSession::install(std::unique_ptr<engine::Project> project, bool recovered)
{
    recovered_ = recovered;
    stop_and_rewind();
    show(std::move(project));
    untitled_ = false;
    note_when_saved();
    watch_for_autosave();
}

std::vector<std::filesystem::path> ProjectSession::state_folders() const
{
    std::vector<std::filesystem::path> folders;
    if (recovered_) {
        folders.push_back(engine::autosave_state_folder(project_->folder()));
    }
    folders.push_back(project_->folder() / "state");
    return folders;
}

std::optional<std::string> ProjectSession::plugin_state(engine::DeviceId device)
{
    engine::PluginStateAnswer answer = engine_.plugins().state(device);
    if (answer.unreadable && std::ranges::count(unread_plugin_states_, device) == 0) {
        unread_plugin_states_.push_back(device);
    }
    return std::move(answer.state);
}

std::vector<engine::DeviceId> ProjectSession::take_unread_plugin_states()
{
    return std::exchange(unread_plugin_states_, {});
}

engine::PluginStateSource ProjectSession::plugin_states()
{
    return engine::PluginStateSource{
        .current = [this](engine::DeviceId device) { return plugin_state(device); },
        .other =
            [this](engine::DeviceId device) { return engine_.plugins().other_state(device); },
        .folders = state_folders()};
}

engine::PluginStateSource ProjectSession::plugin_states_to_save()
{
    engine::PluginStateSource states = plugin_states();
    states.current = [this](engine::DeviceId device) -> std::optional<std::string> {
        if (auto state = plugin_state(device)) {
            return state;
        }
        // It crashed, say. The save removes the recovery copy, so what that holds
        // of the plugin goes into the saved state. A state the plugin refused is
        // left where it is (PRJ-13).
        if (!autosaver_.holds_state(device)
            || engine_.plugins().state_refused(device)) {
            return std::nullopt;
        }
        autosaver_.wait_idle();
        std::ifstream copy(engine::autosave_state_folder(project_->folder())
                               / engine::plugin_state_file_name(
                                   device, project_->track_with(device)
                                               ->device<engine::PluginDevice>(device)
                                               ->in_b),
                           std::ios::binary);
        if (!copy) {
            return std::nullopt;
        }
        return std::string(std::istreambuf_iterator<char>(copy), std::istreambuf_iterator<char>());
    };
    return states;
}

bool ProjectSession::reload_plugins(const std::vector<engine::DeviceId>& devices)
{
    if (devices.empty()) {
        return false;
    }
    autosaver_.wait_idle(); // a copy on its way is there to be read
    std::vector<engine::PluginReload> plugins;
    for (const engine::DeviceId device : devices) {
        std::vector<std::filesystem::path> folders = state_folders();
        if (!recovered_ && autosaver_.holds_state(device)) {
            folders.insert(folders.begin(), engine::autosave_state_folder(project_->folder()));
        }
        plugins.push_back({.device = device, .state_folders = std::move(folders)});
    }
    return engine_.plugins().reload(std::move(plugins));
}

void ProjectSession::watch_for_autosave()
{
    autosaver_.watch(project_->folder(), engine::project_document(*project_), clock_(),
                     history().plugin_revision());
}

void ProjectSession::poll_autosave()
{
    if (!untitled_) {
        const engine::Autosaver::Time now = clock_();
        // With what is being recorded (REC-6).
        const std::optional<engine::Project> so_far =
            autosaver_.due(now) ? recorder_->project_so_far() : std::nullopt;
        (void)autosaver_.poll(so_far ? *so_far : *project_, now, plugin_states(),
                              history().plugin_revision());
    }
}

void ProjectSession::set_default_stretch_mode(engine::StretchMode mode)
{
    default_stretch_mode_ = mode;
    recorder_->set_default_stretch_mode(mode);
    grid_->set_default_stretch_mode(mode);
}

void ProjectSession::set_round_trip(RecordModel::RoundTripSource source)
{
    round_trip_ = std::move(source);
    recorder_->set_round_trip(round_trip_);
}

void ProjectSession::set_output_latency(RecordModel::OutputLatencySource source)
{
    output_latency_ = std::move(source);
    recorder_->set_output_latency(output_latency_);
}

void ProjectSession::set_reference_media_in_place(bool reference)
{
    reference_media_in_place_ = reference;
    grid_->set_reference_media_in_place(reference);
}

void ProjectSession::set_selects_next_scene(bool on)
{
    selects_next_scene_ = on;
    grid_->set_selects_next_scene(on);
}

void ProjectSession::show(std::unique_ptr<engine::Project> project)
{
    // The models and the history refer to the Project: gone before it is
    // replaced. The history starts empty (PRJ-31).
    inputs_.reset();
    mixer_.reset();
    grid_.reset();
    const bool adds_notes = recorder_ != nullptr && recorder_->adds_notes();
    recorder_.reset();
    engine_.set_recording(false);
    editor_.reset();
    project_ = std::move(project);
    ++generation_;
    touched_.reset();
    // A different Project: its plugins load afresh, each with its own state.
    engine_.plugins().forget();
    engine_.release_all(); // what is held is not saved (MOD-25)
    engine_.disarm_all(); // its tracks may have the ids of others (TRK-38)
    engine_.listen_to_sidechain({}); // its devices have the ids of other ones
    engine_.plugins().set_state_folders(state_folders());
    engine_.update(*project_);
    (void)engine_.back_to_timeline(); // its tracks may have the ids of others (GRID-60)
    engine_.update_tempo(*project_); // also where a Scene of the other one set another
    while (engine_.take_scene_change()) {
        // Of the Project before.
    }
    editor_ = std::make_unique<ProjectEditor>(*project_, engine_, clock_, &edit_lock_);
    recorder_ = std::make_unique<RecordModel>(*editor_, engine_);
    recorder_->set_round_trip(round_trip_);
    recorder_->set_output_latency(output_latency_);
    recorder_->set_adds_notes(adds_notes);
    recorder_->set_default_stretch_mode(default_stretch_mode_);
    grid_ = std::make_unique<GridModel>(*editor_, engine_);
    grid_->set_default_stretch_mode(default_stretch_mode_);
    grid_->set_reference_media_in_place(reference_media_in_place_);
    grid_->set_selects_next_scene(selects_next_scene_);
    mixer_ = std::make_unique<MixerModel>(*editor_, engine_);
    inputs_ = std::make_unique<InputModel>(*editor_, engine_, *mixer_, *recorder_);
}

std::optional<engine::PluginParameterDestination> ProjectSession::touched() const
{
    return touched_ && project_->has(*touched_) ? touched_ : std::nullopt;
}

void ProjectSession::set_tempo(engine::Tempo tempo, Gesture gesture)
{
    if (project_->tempo_map().changes_tempo()) {
        engine_.transport().hold_tempo(tempo); // the song keeps its own (TMP-11)
        return;
    }
    editor_->edit(
        played("Change Tempo"), [&] { project_->set_tempo(tempo); }, gesture, Delivery::tempo());
}

void ProjectSession::set_time_signature(engine::TimeSignature signature)
{
    if (project_->tempo_map().changes_signature()) {
        engine_.transport().hold_time_signature(signature);
        return;
    }
    editor_->edit(played("Change Time Signature"),
                  [&] { project_->set_time_signature(signature); });
}

} // namespace evenflow::app
