// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/find.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/input_model.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/app/kept_model.hpp>
#include <evenflow/app/slot_notes.hpp>
#include <evenflow/app/slot_recorder.hpp>
#include <evenflow/app/tap_tempo.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/media_copies.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/background_worker.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

// The Project the window shows, with the models over it, and what the File
// menu does to it: Open, Save and Save As (PRJ-1, PRJ-11).
//
// It starts with a new, untitled Project kept in a scratch folder, which
// receives imported media (AUD-2) until the first Save As gives the Project a
// folder of its own. Opening a Project replaces the Project and its models
// (references to the old ones are then dangling, so a view over them must be
// rebuilt), stops the transport, and hands the new Project and its tempo to
// the engine.
//
// It keeps the Project's undo history (PRJ-30, PRJ-31), which starts empty
// with each Project. Every model edits through editor(); undo(), redo() and
// go_to() put an earlier or later document back and hand it to the engine as
// any edit is (RT-2): with one update, the tempo given to the Transport too.
//
// UI thread only. The engine must outlive the session.
class ProjectSession {
public:
    // The time autosave measures its interval by, and the hand-over of a drag
    // to the engine; tests pass their own.
    using Clock = std::function<engine::Autosaver::Time()>;

    // `launch_quantization` is the global one the new Project starts with
    // (TR-10, UI-10).
    ProjectSession(engine::Engine& engine, std::filesystem::path scratch_folder,
                   engine::MediaServices services = {}, Clock clock = {},
                   engine::LaunchQuantization launch_quantization = {});
    ~ProjectSession();

    ProjectSession(const ProjectSession&) = delete;
    ProjectSession& operator=(const ProjectSession&) = delete;
    ProjectSession(ProjectSession&&) = delete;
    ProjectSession& operator=(ProjectSession&&) = delete;

    [[nodiscard]] engine::Project& project() noexcept { return *project_; }
    // What has that text in its name, the Outboards of the device too (UI-77, UI-155).
    [[nodiscard]] std::vector<Found> find(std::string_view text) const
    {
        return find_in(*project_, text,
                       {.outboards = engine_.connections().outboards,
                        .inputs = engine_.connections().hardware_inputs,
                        .outputs = engine_.connections().hardware_outputs,
                        .cv_outputs = engine_.connections().cv_outputs});
    }
    [[nodiscard]] GridModel& grid() noexcept { return *grid_; }
    [[nodiscard]] MixerModel& mixer() noexcept { return *mixer_; }
    // The Project's undo history. Replaced, as the models are, with the Project.
    [[nodiscard]] UndoHistory& history() noexcept { return editor_->history(); }
    [[nodiscard]] const UndoHistory& history() const noexcept { return editor_->history(); }
    // Every edit of the Project goes through it. Replaced with the Project too.
    [[nodiscard]] ProjectEditor& editor() noexcept { return *editor_; }
    // Record (REC-1). Replaced with the Project.
    [[nodiscard]] RecordModel& recorder() noexcept { return *recorder_; }
    [[nodiscard]] const RecordModel& recorder() const noexcept { return *recorder_; }
    // What is recorded into the Grid.
    [[nodiscard]] SlotRecorder& slots() noexcept { return *slots_; }
    [[nodiscard]] const SlotRecorder& slots() const noexcept { return *slots_; }
    // What is played into the clips of Slots.
    [[nodiscard]] SlotNotes& slot_notes() noexcept { return *slot_notes_; }
    // Whether anything is being recorded, or written to the media folder.
    [[nodiscard]] bool records() const;
    // Those that were found when it was opened and that the user has not settled.
    [[nodiscard]] std::vector<engine::ListedRecording> recordings_to_settle() const;
    // Keep what was played (REC-38), and how far back that reaches in every Project.
    [[nodiscard]] KeptModel& kept() noexcept { return *kept_; }
    [[nodiscard]] const KeptModel& kept() const noexcept { return *kept_; }
    // Sound files longer than this many seconds are played from the disk, and with 0 none are
    // (DSK-1): those that are opened from now on.
    void set_from_disk_if_longer_than(int seconds);
    // Has clips offline whose sound the disk does not give any more (DSK-7).
    void let_go_of_unreadable();
    void set_kept_minutes(int minutes)
    {
        kept_minutes_ = minutes;
        kept_->set_minutes(minutes);
    }
    // Looks after them all: call regularly, often enough that the engine's queue does not fill up.
    void poll_recordings();
    // Ends them and writes what there is, for when the Project is about to go.
    void finish_recordings();
    // What comes in, and what is armed.
    [[nodiscard]] InputModel& inputs() noexcept { return *inputs_; }
    // Lock (UI-110), which stays as it is when another Project comes.
    [[nodiscard]] EditLock& edit_lock() noexcept { return edit_lock_; }

    // Counts the Projects the session has shown: it changes whenever the
    // Project is replaced (a new one, an opened one). Track ids are only
    // unique within a Project, so a menu or a picker that outlives an Open
    // keeps this with the id and acts on neither if it has changed.
    //
    // An undo or a redo does not change it. The Project never makes an id
    // twice while it is open, undone or not (Project::restore()), so a
    // {generation, id} kept across an undo still names the same clip, track
    // or device, or names nothing if the undo took it away.
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }

    // ---- Undo (PRJ-30) ------------------------------------------------------
    //
    // Take back the last step, or do again the one taken back, and hand the
    // Project to the engine. Return false, changing nothing, if there is none.
    // Clips playing that are in both documents play on.
    bool undo() { return editor_->undo(); }
    bool redo() { return editor_->redo(); }
    // Puts the document back as it was after `position` steps of the history
    // (PRJ-32), as undo() and redo() do.
    bool go_to(std::size_t position) { return editor_->go_to(position); }

    // ---- The touched parameter (PLG-21) -------------------------------------
    //
    // The parameter whose control the user last took hold of in a plugin's own
    // editor, ready to be mapped (MOD-10). None in a Project just opened, nor
    // while its device is not in the Project. Not part of the document.
    void touch(const engine::PluginParameterDestination& parameter) 
    {
        touched_ = parameter;
        ++touches_;
    }
    // How many times one was, to tell a new touch.
    [[nodiscard]] std::uint64_t touches() const noexcept { return touches_; }
    [[nodiscard]] std::optional<engine::PluginParameterDestination> touched() const;

    // ---- The Project's own settings -----------------------------------------
    //
    // The tempo (TR-4), which the Transport plays at once; the edits of one
    // drag, passed with its Gesture, are one undo step.
    void set_tempo(engine::Tempo tempo, Gesture gesture = {});
    // A tap at so many seconds, of a clock that taps one after the other share (MAP-16): from
    // the second one on it sets the tempo. Returns why it cannot.
    std::string tap_tempo(double seconds);
    // The time signature (TR-5), handed to the engine. Throws
    // std::invalid_argument, changing nothing, unless it is valid.
    void set_time_signature(engine::TimeSignature signature);

    // The Stretch mode new clips start in (AUD-31), from the app's settings;
    // handed to the Grid of every Project the session shows.
    [[nodiscard]] engine::StretchMode default_stretch_mode() const noexcept
    {
        return default_stretch_mode_;
    }
    void set_default_stretch_mode(engine::StretchMode mode);
    // How late what a hardware input brings is, for Record; kept with the settings above.
    void set_round_trip(RecordModel::RoundTripSource source);
    void set_output_latency(RecordModel::OutputLatencySource source);
    // Whether imported files are referenced in place rather than copied
    // (AUD-2); kept across opening and replacing Projects.
    [[nodiscard]] bool reference_media_in_place() const noexcept
    {
        return reference_media_in_place_;
    }
    void set_reference_media_in_place(bool reference);
    // Whether MIDI files are read as MPE where they may be (MPE-9); kept likewise.
    void set_midi_files(engine::MidiFileNotes notes);
    // Whether launching the selected Scene selects the next (GRID-43).
    void set_selects_next_scene(bool on);
    // Whether clips take the automation of their track along (TED-17); for what edits them.
    void set_automation_follows(bool follows) noexcept { automation_follows_ = follows; }
    [[nodiscard]] bool automation_follows() const noexcept { return automation_follows_; }
    // How often the Project is autosaved (PRJ-20), from now on and for every
    // Project the session shows; a minute until set.
    void set_autosave_interval(std::chrono::seconds interval)
    {
        autosaver_.set_interval(interval);
    }

    // True until the Project has a folder of its own: Save then needs one.
    [[nodiscard]] bool untitled() const noexcept { return untitled_; }
    // The name of the Project's folder, or "Untitled".
    [[nodiscard]] std::string title() const;

    // True if the Project differs from what was last saved, or opened (a
    // restored recovery copy differs from the saved document): the app asks
    // before closing or replacing it (UI-20). A new Project nothing has been
    // added to is not changed, so quitting it does not ask. Compares the
    // documents, which takes no I/O but is not free: call it when deciding,
    // not every frame.
    [[nodiscard]] bool has_unsaved_changes() const;

    // How long ago the Project was saved (UI-57), also before it was opened; none for one
    // that never was.
    [[nodiscard]] std::optional<std::chrono::seconds> saved_ago() const;

    // Writes the Project into its folder (save_project()). Throws
    // std::logic_error while untitled, and std::filesystem::filesystem_error
    // if it cannot be written.
    void save();
    // Makes `folder`, which must not exist or be empty, the Project's folder
    // (save_project_as()). Throws as save_project_as() does; the Project is
    // then unchanged.
    // The files `copied` are there already (engine::MediaCopies).
    void save_as(const std::filesystem::path& folder,
                 const std::set<std::filesystem::path>& copied = {});
    // The files that save_as() puts into `folder` now, wherever they are linked or copied.
    [[nodiscard]] std::vector<engine::MediaCopies::File>
    files_to_save_as(const std::filesystem::path& folder) const;
    // Puts a new, untitled Project in place of this one, kept in `scratch_folder`
    // until its first Save As, as the one the session starts with is.
    void start_new(std::filesystem::path scratch_folder,
                   engine::LaunchQuantization launch_quantization = {});
    // Keeps a copy of the Project as it is now in `folder`, in place of the one there, for
    // start_from() (PRJ-58). Throws as save_as() does; the one there is then as it was.
    void save_template(const std::filesystem::path& folder);
    // As start_new(), with what the Project in `template_folder` has in it, which is copied to
    // `scratch_folder`. Throws as open() does; the open Project is then unchanged, and
    // `scratch_folder` empty.
    void start_from(const std::filesystem::path& template_folder,
                    std::filesystem::path scratch_folder);
    // Opens the Project in `folder` in place of this one
    // (open_project_migrating()). Throws engine::ProjectFileError if it
    // cannot, and engine::NewerProjectError, naming both versions, for a
    // document saved by a newer Evenflow; the open Project is then unchanged.
    void open(const std::filesystem::path& folder);
    // The schema version of the older document the Project was migrated from
    // when it was opened (PRJ-2), while that document is still what is on
    // disk: the first Save over it asks the user (see UnsavedChangesGuard).
    // Also set after restoring a recovery copy whose saved document is older.
    // Empty for a Project that was not migrated, and again once it is saved
    // (Save, or Save As to a new folder, which leaves the older one alone).
    [[nodiscard]] std::optional<int> migrated_from() const noexcept { return migrated_from_; }

    // True if the Project in `folder` has a recovery copy newer than its saved
    // document (PRJ-21): the app then offers to restore it, open the saved
    // version, or show both, before calling open() or open_recovered().
    [[nodiscard]] static bool has_recovery(const std::filesystem::path& folder);
    // The user chose not to save the changes: their recovery copy goes too, so that it is
    // not offered when the Project is next opened (PRJ-21).
    void give_up_changes();
    // Opens the recovery copy of the Project in `folder`, as open() does. The
    // saved document is left as it is (PRJ-22): the restored Project has
    // unsaved changes until the user saves.
    void open_recovered(const std::filesystem::path& folder);

    // Opens a Project that was never saved and that a crash has left in `folder`
    // (UnsavedProjects, REC-28): it is untitled still.
    void open_unsaved(const std::filesystem::path& folder);
    // How long the recordings are that would go with a Project never saved, in seconds.
    [[nodiscard]] double unsaved_recordings() const;

    // Recordings found (PRJ-50): files of recordings that a crash has left and that the
    // document does not name. Put on new tracks, each where it was played, as one undo step
    // (returns why not, or nothing); or left where they are, and not told of again.
    [[nodiscard]] const std::vector<engine::ListedRecording>& found_recordings() const noexcept
    {
        return found_;
    }
    std::string place_found_recordings();
    void leave_found_recordings();

    // Loads plugins that crashed again (PLG-12), each with its state from the last
    // save or autosave, whichever is the later; a Project never saved has
    // neither, so its plugins start with their defaults. No edit: there is
    // nothing to undo. Return whether there was any to reload.
    bool reload_plugins(const std::vector<engine::DeviceId>& devices);
    bool reload_crashed_plugins() { return reload_plugins(engine_.plugins().crashed()); }

    // The plugins whose state a save or an autosave could not get since the last
    // call, once each: the plugin did not answer, and its file was left as it was.
    [[nodiscard]] std::vector<engine::DeviceId> take_unread_plugin_states();

    // Call regularly (about once a second) from the UI thread: writes a
    // recovery copy when an autosave interval has passed and the Project has
    // unsaved changes (PRJ-20), and every other second while something is recorded (REC-34).
    // The write runs on a background thread. An untitled Project is autosaved from its first
    // recording on (REC-28).
    void poll_autosave();
    // Waits for pending recovery copies to be written (tests, quitting).
    void finish_autosave() { autosaver_.wait_idle(); }
    [[nodiscard]] const engine::Autosaver& autosaver() const noexcept { return autosaver_; }

private:
    void show(std::unique_ptr<engine::Project> project);
    void begin_untitled(std::unique_ptr<engine::Project> project);
    void show_new(std::filesystem::path scratch_folder,
                  engine::LaunchQuantization launch_quantization);
    void stop_and_rewind();
    void note_when_saved();
    void install(std::unique_ptr<engine::Project> project, bool recovered);
    // Where the plugins of the Project find their state (PRJ-13): the saved
    // state, and, for a restored recovery copy, its own first (PRJ-22).
    [[nodiscard]] std::vector<std::filesystem::path> state_folders() const;
    // What an autosave asks the engine's plugins for; and what a save does, which
    // takes the state of one that crashed from the recovery copy it replaces.
    // The state of a plugin as it is now, if there is one and the plugin answers.
    [[nodiscard]] std::optional<std::string> plugin_state(engine::DeviceId device);
    [[nodiscard]] engine::PluginStateSource plugin_states();
    [[nodiscard]] engine::PluginStateSource plugin_states_to_save();
    void watch_for_autosave();
    // The recordings of the Project that the saved document may not name.
    [[nodiscard]] std::vector<engine::ListedRecording> unsaved_files() const;
    void keep_list();
    // The Project with what is being recorded, if anything is.
    [[nodiscard]] std::optional<engine::Project> recorded_so_far() const;
    // Those that are listed in the folder, with files that can be read.
    [[nodiscard]] static std::vector<engine::ListedRecording>
    listed_in(const std::filesystem::path& folder);
    // Sorts them into those that the Project names, and those that are found.
    void sort_out(std::vector<engine::ListedRecording> listed);

    engine::Engine& engine_;
    engine::MediaServices services_;
    std::unique_ptr<engine::Project> project_;
    EditLock edit_lock_;
    std::unique_ptr<ProjectEditor> editor_;
    std::unique_ptr<RecordModel> recorder_;
    std::unique_ptr<SlotRecorder> slots_; // which that hears for
    std::unique_ptr<SlotNotes> slot_notes_; // and this
    bool main_recorded_ = false;
    std::unique_ptr<KeptModel> kept_;       // the same
    int kept_minutes_ = KeptModel::default_minutes;
    std::unique_ptr<GridModel> grid_;
    std::unique_ptr<MixerModel> mixer_;
    std::unique_ptr<InputModel> inputs_; // after the mixer and the recorder
    bool untitled_ = true;
    std::optional<engine::Autosaver::Time> saved_at_;
    // The Project was restored from its recovery copy and not saved since: its
    // plugins' state is in `autosave/state`, where the saved one may be older.
    bool recovered_ = false;
    std::optional<int> migrated_from_;
    std::vector<engine::ListedRecording> found_;
    std::vector<engine::ListedRecording> restored_; // that the recovery copy named
    bool autosaves_ = false;                        // it has a folder, or was recorded into
    bool recorded_ = false;                         // at the last poll_autosave()
    std::uint64_t recordings_seen_ = 0;             // there
    engine::StretchMode default_stretch_mode_ = engine::StretchMode::high_quality;
    RecordModel::RoundTripSource round_trip_;
    RecordModel::OutputLatencySource output_latency_;
    bool reference_media_in_place_ = false;
    engine::MidiFileNotes midi_files_ = engine::MidiFileNotes::plain;
    bool automation_follows_ = true;
    bool selects_next_scene_ = false;
    std::uint64_t generation_ = 0;
    std::optional<engine::PluginParameterDestination> touched_;
    std::uint64_t touches_ = 0;
    TapTempo taps_;
    Clock clock_;
    // The document as last saved or opened, which changes are measured from.
    std::string saved_document_;
    engine::BackgroundWorker autosave_worker_;
    engine::Autosaver autosaver_;
    std::vector<engine::DeviceId> unread_plugin_states_;
};

} // namespace evenflow::app
