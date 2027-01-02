// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/project_session.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/recording_list.hpp>
#include <evenflow/engine/stretch.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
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
    begin_untitled(std::move(project));
}

void ProjectSession::begin_untitled(std::unique_ptr<engine::Project> project)
{
    recovered_ = false;
    migrated_from_.reset();
    untitled_ = true;
    saved_at_.reset();
    show(std::move(project));
    saved_document_ = engine::project_document(*project_);
    history().mark_saved();
}

void ProjectSession::start_new(std::filesystem::path scratch_folder,
                               engine::LaunchQuantization launch_quantization)
{
    autosaver_.unwatch();
    stop_and_rewind();
    show_new(std::move(scratch_folder), launch_quantization);
}

void ProjectSession::save_template(const std::filesystem::path& folder)
{
    namespace fs = std::filesystem;
    fs::path made = folder;
    made += ".new";
    fs::path before = folder;
    before += ".old";
    fs::remove_all(made);
    engine::Project copy = *project_;
    engine::save_project_as(copy, made, {}, plugin_states_to_save());
    fs::remove_all(before);
    if (fs::exists(folder)) {
        fs::rename(folder, before);
    }
    fs::rename(made, folder);
    std::error_code ignored;
    fs::remove_all(before, ignored);
}

void ProjectSession::start_from(const std::filesystem::path& template_folder,
                                std::filesystem::path scratch_folder)
{
    namespace fs = std::filesystem;
    std::unique_ptr<engine::Project> project;
    try {
        // Linked where that can be, since a Project never writes into a file of its media.
        for (const fs::directory_entry& each : fs::recursive_directory_iterator(template_folder)) {
            const fs::path to = scratch_folder / fs::relative(each.path(), template_folder);
            if (each.is_directory()) {
                fs::create_directories(to);
                continue;
            }
            std::error_code not_linked;
            fs::create_hard_link(each.path(), to, not_linked);
            if (not_linked) {
                fs::copy_file(each.path(), to);
            }
        }
        project = std::make_unique<engine::Project>(
            engine::open_project_migrating(scratch_folder, services_).project);
        // It was never saved: what is in the folder is no Project until then.
        fs::remove(scratch_folder / engine::project_document_name);
    } catch (...) {
        project.reset(); // which may have files of it open
        std::error_code ignored;
        for (fs::directory_iterator each(scratch_folder, ignored), end; !ignored && each != end;
             each.increment(ignored)) {
            std::error_code left;
            fs::remove_all(each->path(), left);
        }
        throw;
    }
    autosaver_.unwatch();
    stop_and_rewind();
    begin_untitled(std::move(project));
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
           || editor_->history().plugins_unsaved()
           || (untitled_ && !unsaved_files().empty()); // which go with it, also when undone
}

void ProjectSession::save()
{
    if (untitled_) {
        throw std::logic_error("an untitled Project is saved with Save As");
    }
    // The plugins' state first, with the document; a recovered Project's state
    // that the plugins could not give is carried from its recovery copy.
    // With what is being recorded, which goes on (REC-36).
    const std::optional<engine::Project> so_far = recorded_so_far();
    engine::save_project(so_far ? *so_far : *project_, {}, plugin_states_to_save());
    recovered_ = false;
    engine_.plugins().set_state_folders(state_folders());
    migrated_from_.reset();
    saved_document_ = engine::project_document(*project_);
    history().mark_saved();
    autosaver_.saved(saved_document_, clock_(), history().plugin_revision());
    saved_at_ = clock_();
    restored_.clear();
    recorder_->forget_files();
    slots_->forget_files();
    keep_list();
}

std::vector<engine::MediaCopies::File>
ProjectSession::files_to_save_as(const std::filesystem::path& folder) const
{
    std::set<std::filesystem::path> files; // relative to the Project folder
    engine::for_each_media_file(
        project_->tracks(),
        [&](const std::filesystem::path& file, const auto& sound, engine::MediaUse use) {
            std::error_code missing; // which is made again (FRZ-9)
            const bool there =
                use == engine::MediaUse::rendered
                    ? std::filesystem::is_regular_file(project_->folder() / file, missing)
                    : sound != nullptr && !file.is_absolute();
            if (there) {
                files.insert(file);
            }
        });
    for (const engine::ListedRecording& each : unsaved_files()) {
        files.insert(each.file);
    }
    std::vector<engine::MediaCopies::File> all;
    for (const std::filesystem::path& file : files) {
        all.push_back({.from = project_->folder() / file, .to = folder / file});
    }
    return all;
}

void ProjectSession::save_as(const std::filesystem::path& folder,
                             const std::set<std::filesystem::path>& copied)
{
    finish_recordings(); // their files are to move too
    const std::filesystem::path before = project_->folder();
    engine::save_project_as(*project_, folder, {}, plugin_states_to_save(), copied);
    // The recordings that the document does not name go along: one that was undone may be
    // wanted again (REC-35).
    bool all_moved = true;
    for (const engine::ListedRecording& each : unsaved_files()) {
        std::error_code trouble;
        const std::filesystem::path to = folder / each.file;
        if (std::filesystem::exists(to, trouble)
            || !std::filesystem::exists(before / each.file, trouble)) {
            continue;
        }
        std::filesystem::create_directories(to.parent_path(), trouble);
        std::filesystem::create_hard_link(before / each.file, to, trouble);
        if (trouble) {
            trouble.clear();
            std::filesystem::copy_file(before / each.file, to, trouble);
        }
        all_moved = all_moved && !trouble;
    }
    recovered_ = false;
    engine_.plugins().set_state_folders(state_folders());
    migrated_from_.reset();
    saved_document_ = engine::project_document(*project_);
    history().mark_saved();
    const bool first = std::exchange(untitled_, false);
    saved_at_ = clock_();
    watch_for_autosave();
    if (first && all_moved) {
        // Nothing is left there to come back for (REC-28).
        engine::discard_recovery(before);
        std::error_code ignored;
        std::filesystem::remove(engine::recording_list_path(before), ignored);
    }
    restored_.clear();
    recorder_->forget_files();
    slots_->forget_files();
    keep_list();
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
    // Their files stay, but for those of a Project never saved, which go with its folder.
    std::vector<engine::ListedRecording> left = untitled_ ? decltype(found_){} : found_;
    autosave_worker_.post([folder = project_->folder(), left = std::move(left)] {
        try {
            engine::write_recording_list(folder, left);
        } catch (const std::exception&) {
            // It is told of once more, then.
        }
    });
    autosaver_.wait_idle();
}

void ProjectSession::open(const std::filesystem::path& folder)
{
    // Read first, so a Project that cannot be opened changes nothing.
    std::vector<engine::ListedRecording> listed = listed_in(folder);
    auto opened = engine::open_project_migrating(folder, services_);
    install(std::make_unique<engine::Project>(std::move(opened.project)), false);
    sort_out(std::move(listed));
    migrated_from_ = opened.migrated_from;
    saved_document_ = engine::project_document(*project_);
    history().mark_saved();
}

void ProjectSession::open_recovered(const std::filesystem::path& folder)
{
    std::vector<engine::ListedRecording> listed = listed_in(folder); // which mends them
    install(std::make_unique<engine::Project>(engine::read_recovery(folder, services_)), true);
    sort_out(std::move(listed));
    // Unsaved until saved (PRJ-22): measured from the saved document, or from
    // nothing if there is none.
    std::ifstream saved(folder / engine::project_document_name, std::ios::binary);
    saved_document_.assign(std::istreambuf_iterator<char>(saved), std::istreambuf_iterator<char>());
    // A save writes over the saved document, not the recovery copy: if that is
    // an older one, the first save asks (PRJ-2).
    migrated_from_ = engine::older_schema_version(saved_document_);
}

void ProjectSession::open_unsaved(const std::filesystem::path& folder)
{
    open_recovered(folder);
    untitled_ = true;
    saved_at_.reset();
}

double ProjectSession::unsaved_recordings() const
{
    double seconds = 0.0;
    if (untitled_) {
        for (const engine::ListedRecording& each : unsaved_files()) {
            seconds += engine::mend_recording(project_->folder() / each.file).value_or(0.0);
        }
    }
    return seconds;
}

bool ProjectSession::records() const
{
    return recorder_->busy() || slots_->busy() || slot_notes_->busy() || kept_->busy();
}

std::vector<engine::ListedRecording> ProjectSession::recordings_to_settle() const
{
    std::vector<engine::ListedRecording> all = found_;
    all.insert(all.end(), restored_.begin(), restored_.end());
    return all;
}

std::vector<engine::ListedRecording> ProjectSession::unsaved_files() const
{
    std::vector<engine::ListedRecording> all = recordings_to_settle();
    std::vector<engine::ListedRecording> made = recorder_->files();
    slots_->add_files(made);
    all.insert(all.end(), made.begin(), made.end());
    return all;
}

void ProjectSession::poll_recordings()
{
    recorder_->poll();
    slots_->poll();
    slot_notes_->poll();
    kept_->poll();
    if (const bool now = engine_.recorder().records_main();
        std::exchange(main_recorded_, now) != now) {
        editor_->hand_over(); // Listen rests meanwhile (TRK-33)
    }
}

void ProjectSession::finish_recordings()
{
    kept_->finish();
    slot_notes_->finish();
    slots_->finish(); // before that: Record waits for its clips
    recorder_->finish();
}

std::optional<engine::Project> ProjectSession::recorded_so_far() const
{
    std::optional<engine::Project> so_far = recorder_->project_so_far();
    if (slots_->busy() || slot_notes_->busy()) {
        if (!so_far) {
            so_far = *project_;
        }
        slots_->put_so_far(*so_far);
        slot_notes_->put_so_far(*so_far);
    }
    return so_far;
}

void ProjectSession::keep_list()
{
    autosave_worker_.post([folder = project_->folder(), all = unsaved_files()] {
        try {
            engine::write_recording_list(folder, all);
        } catch (const std::exception&) {
            // The files are there all the same, and the autosave says when the disk fails.
        }
    });
}

std::vector<engine::ListedRecording>
ProjectSession::listed_in(const std::filesystem::path& folder)
{
    std::vector<engine::ListedRecording> listed = engine::read_recording_list(folder);
    std::erase_if(listed, [&folder](const engine::ListedRecording& each) {
        return engine::mend_recording(folder / each.file).value_or(0.0) <= 0.0;
    });
    return listed;
}

void ProjectSession::sort_out(std::vector<engine::ListedRecording> listed)
{
    std::set<std::filesystem::path> named;
    engine::for_each_media_file(project_->tracks(),
                                [&named](const std::filesystem::path& file, const auto&,
                                         engine::MediaUse) { named.insert(file); });
    for (engine::ListedRecording& each : listed) {
        (named.contains(each.file) ? restored_ : found_).push_back(std::move(each));
    }
}

std::string ProjectSession::place_found_recordings()
{
    struct Read {
        engine::ListedRecording from;
        std::shared_ptr<const engine::AudioData> audio;
    };
    std::vector<Read> read;
    try {
        for (const engine::ListedRecording& each : found_) {
            read.push_back({each, project_->sound_opener()(project_->folder() / each.file)});
        }
    } catch (const std::exception& error) {
        return std::string("The recordings could not be read: ") + error.what();
    }
    std::string refused = editor_->edit("Place Recordings Found", [&] {
        for (const Read& each : read) {
            const engine::Tick length = static_cast<engine::Tick>(
                static_cast<double>(each.audio->frames()
                                    - std::min<std::uint64_t>(each.from.frame,
                                                              each.audio->frames()))
                / engine::frames_per_tick(each.audio->sample_rate(), each.from.tempo));
            if (length <= 0) {
                continue;
            }
            const engine::TrackId track = project_->add_audio_track(each.from.track);
            engine::TimelineClip placed = project_->recorded_clip(each.from.file, each.audio);
            engine::AudioClip& clip = *placed.clip.audio();
            clip.stretch = true;
            clip.stretch_mode = default_stretch_mode_;
            clip.source_tempo = each.from.tempo;
            clip.anchors = {{.sample = static_cast<std::size_t>(each.from.frame), .tick = 0},
                            {.sample = each.audio->frames(), .tick = length}};
            clip.start_tick = 0;
            clip.end_tick = length;
            (void)project_->place_clip(track, std::move(placed), each.from.at);
        }
    });
    if (refused.empty()) {
        restored_.insert(restored_.end(), found_.begin(), found_.end()); // until it is saved
        found_.clear();
    }
    return refused;
}

void ProjectSession::leave_found_recordings()
{
    found_.clear();
    keep_list();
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
    autosaves_ = true;
}

void ProjectSession::poll_autosave()
{
    const engine::Autosaver::Time now = clock_();
    const bool busy = records();
    // Also one that was over before anyone looked.
    const std::uint64_t written = recorder_->written() + slots_->written() + slot_notes_->written()
                                  + kept_->written();
    const bool ended = std::exchange(recordings_seen_, written) != written;
    if ((busy || ended) && !autosaves_) {
        // From now on there is something that cannot be made again (REC-28).
        autosaver_.watch(project_->folder(), {}, now, history().plugin_revision());
        autosaves_ = true;
    }
    if (busy) {
        recorded_ = true;
        if (autosaver_.due_while_recording(now)) {
            if (std::optional<engine::Project> so_far = recorded_so_far()) {
                autosaver_.copy_while_recording(
                    std::make_unique<const engine::Project>(std::move(*so_far)), unsaved_files(),
                    now);
            }
        }
    } else if (std::exchange(recorded_, false) || ended) {
        autosaver_.hurry(now); // it is in the Project now, whole
    }
    if (autosaves_) {
        // With what is being recorded (REC-6).
        const std::optional<engine::Project> so_far =
            autosaver_.due(now) ? recorded_so_far() : std::nullopt;
        if (autosaver_.poll(so_far ? *so_far : *project_, now, plugin_states(),
                            history().plugin_revision())) {
            keep_list();
        }
    }
}

void ProjectSession::set_default_stretch_mode(engine::StretchMode mode)
{
    default_stretch_mode_ = mode;
    recorder_->set_default_stretch_mode(mode);
    slots_->set_default_stretch_mode(mode);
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

void ProjectSession::set_from_disk_if_longer_than(int seconds)
{
    const double limit = seconds > 0 ? static_cast<double>(seconds)
                                     : std::numeric_limits<double>::infinity();
    services_.from_disk.longer_than = limit;
    project_->set_from_disk_if_longer_than(limit);
}

void ProjectSession::let_go_of_unreadable()
{
    if (project_->let_go_of_unreadable()) {
        engine_.update(*project_, project_->snapshot());
    }
}

void ProjectSession::set_reference_media_in_place(bool reference)
{
    reference_media_in_place_ = reference;
    grid_->set_reference_media_in_place(reference);
}

void ProjectSession::set_midi_files(engine::MidiFileNotes notes)
{
    midi_files_ = notes;
    grid_->set_midi_files(notes);
}

void ProjectSession::set_selects_next_scene(bool on)
{
    selects_next_scene_ = on;
    grid_->set_selects_next_scene(on);
}

void ProjectSession::show(std::unique_ptr<engine::Project> project)
{
    found_.clear();
    restored_.clear();
    autosaves_ = false;
    recorded_ = false;
    recordings_seen_ = 0;
    // The models and the history refer to the Project: gone before it is
    // replaced. The history starts empty (PRJ-31).
    inputs_.reset();
    mixer_.reset();
    grid_.reset();
    kept_.reset();
    slot_notes_.reset();
    slots_.reset();
    recorder_.reset();
    engine_.recorder().set_on(false);
    editor_.reset();
    project_ = std::move(project);
    ++generation_;
    touched_.reset();
    // A different Project: its plugins load afresh, each with its own state.
    engine_.plugins().forget();
    engine_.release_all(); // what is held is not saved (MOD-25)
    engine_.recorder().disarm_all(); // its tracks may have the ids of others (TRK-38)
    engine_.listen_to_sidechain({}); // its devices have the ids of other ones
    engine_.plugins().set_state_folders(state_folders());
    engine_.update(*project_, project_->snapshot());
    (void)engine_.back_to_timeline(); // its tracks may have the ids of others (GRID-60)
    engine_.update_tempo(*project_); // also where a Scene of the other one set another
    while (engine_.take_scene_change()) {
        // Of the Project before.
    }
    editor_ = std::make_unique<ProjectEditor>(*project_, engine_, clock_, &edit_lock_);
    recorder_ = std::make_unique<RecordModel>(*editor_, engine_);
    recorder_->set_round_trip(round_trip_);
    recorder_->set_output_latency(output_latency_);
    recorder_->set_default_stretch_mode(default_stretch_mode_);
    slots_ = std::make_unique<SlotRecorder>(*editor_, engine_, *recorder_);
    slots_->set_default_stretch_mode(default_stretch_mode_);
    slot_notes_ = std::make_unique<SlotNotes>(*editor_, engine_, *recorder_);
    kept_ = std::make_unique<KeptModel>(*editor_, engine_, *recorder_);
    kept_->set_minutes(kept_minutes_);
    grid_ = std::make_unique<GridModel>(*editor_, engine_);
    grid_->set_slot_recorder(slots_.get(), slot_notes_.get());
    grid_->set_default_stretch_mode(default_stretch_mode_);
    grid_->set_reference_media_in_place(reference_media_in_place_);
    grid_->set_midi_files(midi_files_);
    grid_->set_selects_next_scene(selects_next_scene_);
    mixer_ = std::make_unique<MixerModel>(*editor_, engine_);
    inputs_ = std::make_unique<InputModel>(*editor_, engine_, *mixer_, *recorder_, *slots_);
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
        played("Change Tempo"), [&] { project_->set_tempo(tempo); }, gesture);
}

std::string ProjectSession::tap_tempo(double seconds)
{
    if (engine_.follows_clock()) {
        return "The tempo is that of the MIDI input with Sync on.";
    }
    if (const auto tempo = taps_.tap(seconds)) {
        set_tempo(*tempo, taps_.gesture());
    }
    return {};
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
