// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/copied_clips.hpp>
#include <evenflow/app/grid_layout.hpp>
#include <evenflow/app/plugin_state_copies.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/project.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

class SlotNotes;
class SlotRecorder;

// The launch quantization values the user can choose (TR-10), in menu order:
// None, the bar and note values from longest to shortest, then their
// triplets.
[[nodiscard]] std::vector<engine::LaunchQuantization> launch_quantization_choices();
// How a value is shown: "None", "4 bars", "1 bar", "1/16", "1/8 triplet".
[[nodiscard]] std::string launch_quantization_name(engine::LaunchQuantization quantization);
// The launch modes (GRID-30), in menu order.
inline constexpr std::array launch_mode_choices{
    engine::LaunchMode::trigger, engine::LaunchMode::gate, engine::LaunchMode::toggle,
    engine::LaunchMode::repeat};
[[nodiscard]] std::string launch_mode_name(engine::LaunchMode mode);

// A colour the user can pick for a track, a Scene or a clip, with its name
// for the menu. Choosing none (a null colour) restores the default.
struct NamedColour {
    std::string name;
    engine::Colour colour;
};
[[nodiscard]] const std::vector<NamedColour>& colour_choices();

// What the Grid view shows and does (UI-3, GRID-3), without any widgets:
// tracks are columns and Scenes rows, addressed by position. Every edit goes
// to the Project and is handed to the engine at once, so it is heard from
// the next audio block, and is a step of the undo history, if there is one
// (PRJ-30), named as the Edit menu shows it ("Move Clip").
//
// UI thread only. The Project and the engine must outlive the model.
class GridModel {
public:
    // How one Slot looks.
    //
    // A Group's stands for those of the tracks in it (GRP-6): it is filled,
    // playing or pending if any of them is, and its name says how many clips
    // there are, and how many of them play (UI-73).
    struct SlotView {
        bool filled = false;
        bool stop_mark = false; // it is empty and stops its track with its Scene (GRID-40)
        std::string name{}; // the clip's name, empty for an empty Slot
        bool playing = false;
        // Launched, and waiting for its quantization boundary (GRID-5).
        bool pending = false;
        // The transport's boundary it waits for, as bars, beats and sixteenths from now:
        // "0.2.2", if it is known; and the same while it plays and waits to stop (UI-70).
        std::string pending_left{};
        std::string stop_left{};
        bool active = true;    // else it does not play when launched (AUD-46, MID-10)
        double progress = 0.0; // 0 to 1 through the clip while playing
        engine::LaunchMode launch_mode = engine::LaunchMode::trigger; // the clip's
        bool next_action = false; // the clip has one that is on (UI-35)
        bool reversed = false;    // the clip plays backwards (TED-10)
        bool frozen = false;      // it plays what was rendered of it (FRZ-1)
        // While it plays, how long until that is due, as bars and beats: "1.2".
        std::string next_left{};
        // The clip's own colour, else its track's (AUD-45); empty for neither.
        std::optional<engine::Colour> colour{};
        // The clip's media is missing or unusable, so it plays silence
        // (AUD-50, UI-22): the cell shows it, and `offline_reason` says why in
        // words, naming the file.
        bool offline = false;
        std::string offline_reason{};
        // The file as the clip names it, to link or search for.
        std::filesystem::path offline_file{};
        // An empty Slot of an armed track has a record control in place of its stop mark
        // (GRID-72), and what is recorded there says how much there is of it (UI-144).
        enum class Record : std::uint8_t { no, can, waits, records, ends };
        Record record = Record::no;
        std::string record_words{}; // "0.2.2", "3 bars", "3 of 8", "Ends 0.2.2"
        std::string record_more{};  // "open end", "5 left", "7 bars"
        // Whether what is played is added to its notes (GRID-76); none without that control.
        std::optional<bool> adds_notes{};
        std::optional<double> record_part{}; // of the length it is to have, 0 to 1

        friend bool operator==(const SlotView&, const SlotView&) = default;
    };

    // What a track is with, the Timeline or the Grid (GRID-60, UI-123). A Group stands for
    // the tracks in it: it is with the Grid if one of them is that has clips on its Timeline.
    struct Side {
        bool with_grid = false;
        bool on_timeline = false; // it has clips there
        std::string plays{};      // the clip that does, from either; none for a Group
        // While it waits to go back to the Timeline, how long until then, as in SlotView; or
        // "" where that is not known.
        std::optional<std::string> back_left{};
        // Whether Back to Timeline stands beside it.
        [[nodiscard]] bool can_go_back() const { return with_grid && on_timeline; }
        friend bool operator==(const Side&, const Side&) = default;
    };

    // What happens next by itself (UI-74, UI-128): the soonest launch, stop, Next Action or
    // Back to Timeline that waits, or clip that starts on a track with the Timeline.
    struct NextChange {
        std::string left;     // as in SlotView
        std::size_t track = 0; // the first that it happens on
        std::string what;     // the clip that starts, "Stop", "Next Action", "Back to Timeline"
        std::size_t others = 0; // that something happens on at the same time
        std::string playing;  // there until then, if anything is
        std::string coming;   // then, as far as it is known (UI-101)
        friend bool operator==(const NextChange&, const NextChange&) = default;
    };

    // What launching a Scene would do to a track now (GRID-10, UI-86).
    struct SceneEffect {
        enum class Does {
            starts, // the Scene's clip; again, if it is the one that plays
            stops,
            plays_on, // its empty Slot has no stop mark, or its clip is not active
            stays_silent,
        };
        std::size_t track = 0;
        Does does = Does::stays_silent;
        std::string clip{}; // that starts
        std::string now{};  // that plays now
        friend bool operator==(const SceneEffect&, const SceneEffect&) = default;
    };

    // What is selected, as positions at this moment (an edit can move it, see
    // selection()). The detail area shows the clip, or the selected track's or
    // Main's chain, from this.
    struct Selection {
        // A Slot is a clip or an empty Slot; a Group's has no clip of its own.
        enum class Kind { none, track, scene, clip, empty_slot, main };
        Kind kind = Kind::none;
        std::size_t track = 0; // for track, clip and empty_slot
        std::size_t scene = 0; // for scene, clip and empty_slot
        friend bool operator==(const Selection&, const Selection&) noexcept = default;
    };

    GridModel(ProjectEditor& editor, engine::Engine& engine);

    [[nodiscard]] std::size_t track_count() const noexcept { return project_.tracks().size(); }
    [[nodiscard]] std::size_t scene_count() const noexcept { return project_.scene_count(); }
    [[nodiscard]] std::string track_name(std::size_t track) const;
    [[nodiscard]] bool is_midi_track(std::size_t track) const;
    // A Group holds other tracks, and no clips (GRP-1, GRP-3).
    [[nodiscard]] bool is_group(std::size_t track) const;
    // A Return is fed by Sends, has no Slots, and stands right of the tracks
    // (SEND-1, UI-30).
    [[nodiscard]] bool is_return(std::size_t track) const;
    // The Groups it is in, the outermost first, and itself if it is one.
    [[nodiscard]] std::vector<std::size_t> groups_over(std::size_t track) const;
    // The tracks with a column: those in no folded Group (GRP-5, UI-30).
    [[nodiscard]] std::vector<std::size_t> shown_tracks() const
    {
        return project_.shown_tracks();
    }
    [[nodiscard]] bool is_folded(std::size_t track) const;
    // Folds a Group, or unfolds it: no edit, so no undo step. What is selected
    // in it gives way to the Group. Does nothing for another track.
    void fold(std::size_t track, bool folded);
    // Selects, for what is selected in a folded Group, that Group: for the view
    // to call when an undo may have put something there.
    void select_shown();
    [[nodiscard]] SlotView slot(std::size_t track, std::size_t scene) const;
    // Whether the Project has a clip there. A Slot whose recording has just ended shows one
    // (SlotView::filled) before it does, and nothing can be done to that yet.
    [[nodiscard]] bool holds_clip(std::size_t track, std::size_t scene) const;
    [[nodiscard]] std::optional<NextChange> next_change() const;
    [[nodiscard]] Side side(std::size_t track) const;
    // Whether anything is on the Timeline, and whether a track that has clips there is with
    // the Grid, so that All back to Timeline does something (UI-123).
    [[nodiscard]] bool uses_timeline() const;
    [[nodiscard]] bool any_can_go_back() const;
    // Back to Timeline for a track or a Group, or for all (GRID-63): on the next boundary of
    // the launch quantization, or at once while the transport is stopped.
    void back_to_timeline(std::size_t track);
    void all_back_to_timeline();
    // The Next Action of what a track plays (UI-101): how long until it is due, and what
    // comes then.
    struct WaitingAction {
        std::string left;
        std::string coming;
        friend bool operator==(const WaitingAction&, const WaitingAction&) = default;
    };
    [[nodiscard]] std::optional<WaitingAction> waiting_action(std::size_t track) const;
    // For each track that has Slots of its own, in their order.
    [[nodiscard]] std::vector<SceneEffect> scene_effects(std::size_t scene) const;
    [[nodiscard]] std::optional<engine::Colour> track_colour(std::size_t track) const;
    [[nodiscard]] std::optional<engine::Colour> scene_colour(std::size_t scene) const;

    // Tracks and Scenes by identity. A position changes when tracks or Scenes
    // are added, removed or moved; an id does not, so a menu, a drag or an
    // editor that stays open while the Grid changes keeps what it is about
    // and acts on that, or on nothing once it is gone.
    [[nodiscard]] std::vector<engine::TrackId> track_ids() const;
    [[nodiscard]] std::vector<engine::SceneId> scene_ids() const;
    [[nodiscard]] std::optional<std::size_t> track_position(engine::TrackId track) const;
    [[nodiscard]] std::optional<std::size_t> scene_position(engine::SceneId scene) const;
    // The Scene whose Slot on this track holds the clip; none if it has gone.
    [[nodiscard]] std::optional<std::size_t> scene_of(std::size_t track, engine::ClipId clip) const;
    [[nodiscard]] std::optional<engine::ClipId> clip_in(std::size_t track, std::size_t scene) const;
    // Throw std::out_of_range for a position that does not exist.
    [[nodiscard]] engine::TrackId track_id(std::size_t track) const;
    [[nodiscard]] engine::SceneId scene_id(std::size_t scene) const;

    // Imports `file` into a Slot, replacing its clip: an audio file on an
    // Audio Track, a Standard MIDI File on a MIDI Track (MID-2), where a file
    // with several tracks fills the Slots below as well. Returns an empty
    // string, or a message for the user saying why the file was not imported.
    // With a gesture, one file after the other is one undo step (BRW-7).
    std::string import_file(std::size_t track, std::size_t scene,
                            const std::filesystem::path& file, Gesture gesture = {});
    // Reads such a file into clips for the Timeline (TED-18), which kind by its name's ending:
    // a clip for each track of a MIDI file that has notes. Call it inside of an edit, for
    // audio is copied into the Project. Else it says why not.
    struct ReadFile {
        std::vector<engine::TimelineClip> clips{};
        std::string message;
    };
    [[nodiscard]] ReadFile read_file(const std::filesystem::path& file);
    // The clip of a Slot, to paste elsewhere (TED-19): none for an empty Slot, or for a clip
    // whose length is not known, as its file is missing.
    [[nodiscard]] CopiedClips copied(std::size_t track, std::size_t scene) const;
    // All the clips of Slots that are selected, as far apart as they are; those whose file is
    // missing are left out.
    [[nodiscard]] CopiedClips copied_slots() const;
    // Puts clips into the Slots from that one on: those of one track below each other, and
    // the next track's on the next track of their kind. Selects the first. Returns why not.
    std::string put_clips(const CopiedClips& clips, std::size_t track, std::size_t scene);
    // What ranges its automation has is asked of plugins and CV outputs; without it, of none.
    void set_surroundings(std::function<engine::DestinationSurroundings()> around)
    {
        around_ = std::move(around);
    }
    // The same from the Slot that is selected.
    std::string paste_clips(const CopiedClips& clips);
    // The Stretch mode an imported audio clip starts in (AUD-31): Smooth
    // until the app says otherwise (its setting). Clips already there keep
    // theirs.
    [[nodiscard]] engine::StretchMode default_stretch_mode() const noexcept
    {
        return default_stretch_mode_;
    }
    void set_default_stretch_mode(engine::StretchMode mode) noexcept { default_stretch_mode_ = mode; }
    // Whether an imported audio file is referenced where it is instead of being
    // copied into the Project folder (AUD-2, PRJ-4): the app's setting; copied
    // until it says otherwise.
    [[nodiscard]] bool reference_media_in_place() const noexcept { return reference_media_in_place_; }
    void set_reference_media_in_place(bool reference) noexcept { reference_media_in_place_ = reference; }
    // Whether MIDI files are read as MPE where they may be (MPE-9).
    void set_midi_files(engine::MidiFileNotes notes) noexcept { midi_files_ = notes; }
    // Collect (PRJ-12): copies the files clips reference in place into the
    // Project folder and updates the clips, as one undoable step; none if
    // there is nothing to collect. Sets *collected, if given, to the number of
    // clips changed. Returns an empty string, or a message saying why not (the
    // Project is then unchanged).
    std::string collect_media(std::size_t* collected = nullptr);
    // The media files that are missing or unusable, each once with the clips
    // that name it (AUD-50).
    [[nodiscard]] std::vector<engine::OfflineMedia> offline_media() const
    {
        return project_.offline_media();
    }
    // One missing file and the file chosen for it.
    struct MediaLink {
        std::filesystem::path missing; // as the clips name it
        std::filesystem::path file;    // the file that is there
    };
    // Relinks (AUD-50): every clip that names a link's missing file is pointed
    // at its chosen file, kept where the import rules say (AUD-2; a file inside
    // the Project folder stays where it is), as one undoable step "Relink
    // Media" however many files there are. A file that is not audio, or does
    // not hold what its clips play, changes nothing and is told of in the
    // message; the others are still linked. Sets *relinked, if given, to the
    // number of clips linked. Returns an empty string, or the messages for the
    // user, one to a line.
    std::string relink_media(const std::vector<MediaLink>& links, std::size_t* relinked = nullptr);
    // Creates an empty MIDI clip in a Slot of a MIDI Track, replacing its clip
    // (MID-1). Returns an empty string, or a message saying why not.
    std::string create_midi_clip(std::size_t track, std::size_t scene);
    // Empties a Slot; a clip playing there fades out.
    void remove_clip(std::size_t track, std::size_t scene);

    // Lock is on (UI-110), and has said so: for what only leads to an edit.
    [[nodiscard]] bool held_back() const { return editor_.holds_back(); }

    // Editing (GRID-6). Tracks and Scenes are addressed by position. Each
    // edit reaches the engine as a new render graph, so it works while
    // playing: clips it does not touch play on, and what it removes fades
    // out. Positions out of range throw std::out_of_range.
    // Add a track after the others, left of the Returns, or a Return after the
    // Returns, and return its position. With no name, the track is called
    // "Audio 2", "MIDI 1" and so on: the first number not in use.
    std::size_t add_audio_track(const std::string& name = {});
    std::size_t add_midi_track(const std::string& name = {});
    std::size_t add_group(const std::string& name = {});
    std::size_t add_return(const std::string& name = {});
    // Returns why it refused, as remove_tracks() does: a track that is recorded stays (REC-36).
    std::string remove_track(std::size_t track);
    std::string remove_tracks(const std::vector<engine::TrackId>& tracks);
    // Why these tracks, one of which is recorded, cannot be deleted now (REC-36), or nothing.
    [[nodiscard]] std::string why_tracks_stay(const std::vector<engine::TrackId>& tracks) const;
    // Adds the copy after the track and returns its position.
    std::size_t duplicate_track(std::size_t track);
    void rename_track(std::size_t track, const std::string& name);
    void set_track_colour(std::size_t track, std::optional<engine::Colour> colour);
    // Moves a track to position `to`.
    void move_track(std::size_t track, std::size_t to);
    // Moves a track past the one beside it, within the Group it is in. A Group
    // takes what it holds along, and is passed whole. Return the track's
    // position after it, which is unchanged where there is none to pass.
    std::size_t move_track_left(std::size_t track);
    std::size_t move_track_right(std::size_t track);
    [[nodiscard]] bool can_move_left(std::size_t track) const;
    [[nodiscard]] bool can_move_right(std::size_t track) const;

    // Where a track dropped at a point of the Grid's columns goes (GRP-2).
    struct TrackDrop {
        std::optional<engine::TrackId> group;  // into this Group, or into none
        std::optional<engine::TrackId> before; // before this, or after all in it
        std::size_t position = 0;              // the track this puts it before
    };
    // At the edge of a column it goes before or after that, in the same Group;
    // on the middle of one it takes its place, and on the middle of a Group it
    // goes into that, after what is there. A folded Group is one column: after
    // it is after what it holds. The point's column is a track's position. Past
    // the columns, or on a Return, it goes after all the tracks, into no Group.
    // A Return goes only among the Returns. Nothing on the middle of the track
    // itself, and where a Group would go into itself.
    [[nodiscard]] std::optional<TrackDrop>
    track_drop(std::size_t dragged, std::optional<grid_layout::ColumnPoint> point) const;
    // Drops the track there, with the other selected ones if it is selected.
    void drop_track(std::size_t dragged, std::optional<grid_layout::ColumnPoint> point);

    // Adds an empty Scene at the end and returns its position.
    std::size_t add_scene(const std::string& name = {});
    void remove_scene(std::size_t scene);
    // Adds the copy below the Scene and returns its position.
    std::size_t duplicate_scene(std::size_t scene);
    // Adds a Scene below the selected one, or that of the selected Slot, else at the end,
    // with a copy of every clip now playing (GRID-44). Returns its position, or nullopt
    // if nothing plays.
    std::optional<std::size_t> capture_playing_clips();
    [[nodiscard]] bool any_clip_plays() const;
    void rename_scene(std::size_t scene, const std::string& name);
    void set_scene_colour(std::size_t scene, std::optional<engine::Colour> colour);
    // What a Scene sets as its clips start (GRID-45), and how its row header says so: "90 BPM,
    // 3/4", or nothing. While a MIDI clock is followed the tempo does not count (GRID-47).
    void set_scene_tempo(std::size_t scene, std::optional<engine::Tempo> tempo,
                         Gesture gesture = {});
    void set_scene_time_signature(std::size_t scene,
                                  std::optional<engine::TimeSignature> signature,
                                  Gesture gesture = {});
    [[nodiscard]] std::optional<engine::Tempo> scene_tempo(std::size_t scene) const;
    [[nodiscard]] std::optional<engine::TimeSignature>
    scene_time_signature(std::size_t scene) const;
    [[nodiscard]] engine::NextAction scene_next_action(std::size_t scene) const;
    void set_scene_next_action(std::size_t scene, const engine::NextAction& action,
                               Gesture gesture = {});
    [[nodiscard]] std::string scene_time_label(std::size_t scene) const;
    [[nodiscard]] bool ignores_scene_tempos() const;
    // The Project's, which a Scene that is to set one starts from.
    [[nodiscard]] engine::Tempo project_tempo() const;
    [[nodiscard]] engine::TimeSignature project_time_signature() const;
    [[nodiscard]] std::string scene_name(std::size_t scene) const;
    // What a Scene's row header shows (GRID-12): its number, which is its
    // position counted from 1, then its name if it has one.
    [[nodiscard]] std::string scene_label(std::size_t scene) const;
    void move_scene(std::size_t scene, std::size_t to);

    void rename_clip(std::size_t track, std::size_t scene, const std::string& name);
    void set_clip_colour(std::size_t track, std::size_t scene,
                         std::optional<engine::Colour> colour);
    // Copies a clip into the next empty Slot below it and returns that Scene's
    // position; does nothing, and returns nothing, if there is none.
    std::optional<std::size_t> duplicate_clip(std::size_t track, std::size_t scene);
    // Move or copy a clip to another Slot, replacing any clip there. Return
    // an empty string, or a message for the user saying why the clip was
    // refused (an audio clip on a MIDI Track, or a MIDI clip on an Audio Track).
    // What the user is to know of a clip that was moved or copied: that some of its automation
    // stayed behind (CLA-6). Once; empty for nothing.
    [[nodiscard]] std::string take_remark() { return std::exchange(remark_, {}); }
    std::string move_clip(std::size_t from_track, std::size_t from_scene, std::size_t to_track,
                          std::size_t to_scene);
    std::string copy_clip(std::size_t from_track, std::size_t from_scene, std::size_t to_track,
                          std::size_t to_scene);

    // ---- Selection ---------------------------------------------------------
    //
    // What the delete, duplicate and launch shortcuts act on (UI-20), and what
    // the detail area will show. It is kept by id, so it follows the track,
    // Scene or clip when the Grid is edited, and is none once that is gone.
    // Selecting does not touch the Project (PRJ-30).
    //
    // Several tracks can be selected (GRP-2). One of them is the one that
    // selection() gives, whose chain the detail area shows.
    void select_track(std::size_t track);
    // Adds the track to those selected, as that one, or takes it from them.
    void toggle_track(std::size_t track);
    // Selects the tracks from that one up to this, and no others.
    void select_tracks_to(std::size_t track);
    // Makes a track that is selected that one, and keeps the others; selects
    // any other alone.
    void pick_track(std::size_t track);
    // The positions of the selected tracks, in order; none if it is not tracks
    // that are selected.
    [[nodiscard]] std::vector<std::size_t> selected_tracks() const;
    [[nodiscard]] bool is_track_selected(std::size_t track) const;
    void select_scene(std::size_t scene);
    // The Scene below the one that is selected, or that the selected Slot is in; or above it.
    // The first, or the last, if there is none. It stays at the ends.
    void select_next_scene(bool back = false);
    // Selects the Slot, and its clip if it holds one.
    void select_slot(std::size_t track, std::size_t scene);
    struct SlotPlace {
        std::size_t track = 0;
        std::size_t scene = 0;
        friend auto operator<=>(const SlotPlace&, const SlotPlace&) noexcept = default;
    };
    // Several clips can be selected too (UI-173), with a Slot that is the one selection() gives:
    // whose clip the Clip tab shows. Adds the Slot to those selected, as that one, or takes it
    // from them.
    void toggle_slot(std::size_t track, std::size_t scene);
    // Selects the clips in the rectangle from that Slot up to this one, and no others.
    void select_slots_to(std::size_t track, std::size_t scene);
    // That place: where the next step with Shift goes on from.
    [[nodiscard]] SlotPlace slots_end() const;
    // Makes a Slot that is selected that one, and keeps the others; selects any other alone.
    void pick_slot(std::size_t track, std::size_t scene);
    // Every clip of the tracks that are shown. Returns false if there is none.
    bool select_all_clips();
    // The Slots that are selected and hold a clip, by track and then from the top.
    [[nodiscard]] std::vector<SlotPlace> selected_slots() const;
    [[nodiscard]] bool is_slot_selected(std::size_t track, std::size_t scene) const;
    // The clips selected, of Slots or of the Timeline: what a setting of one of them is set for.
    [[nodiscard]] std::vector<engine::ClipId> selected_clip_ids() const;
    // Each a step of all that are selected, which are clips of Slots, or for a colour tracks too.
    void set_selected_colour(std::optional<engine::Colour> colour);
    void set_selected_launch_mode(engine::LaunchMode mode);
    void set_selected_launch_quantization(std::optional<engine::LaunchQuantization> quantization);
    // Moves or copies them, each as far as the one from `from` to `to`, over columns that are
    // shown, and selects them there. Returns why not, and then none has moved.
    std::string carry_slots(SlotPlace from, SlotPlace to, bool copy);
    // Selects Main (MIX-7), which none of the edits below change.
    void select_main() noexcept;
    void clear_selection() noexcept;
    // The clips of the Timeline that are selected, in that order (TimelineEditor), with a
    // track or tracks. Selecting anything here lets go of them.
    [[nodiscard]] std::vector<engine::ClipId>& timeline_clips() noexcept
    {
        return timeline_clips_;
    }
    // The clip that is shown as the selected one: a Slot's, or the last of those (UI-129).
    [[nodiscard]] std::optional<engine::ClipId> selected_clip() const;
    // The place that this one plays now, if it does: ticks in a stretched or MIDI clip, for
    // another frames of its file.
    [[nodiscard]] std::optional<double> place_playing(engine::ClipId clip) const;
    [[nodiscard]] Selection selection() const;
    // Goes up with every selection made, so that a view can tell that what was
    // selected already was selected again.
    [[nodiscard]] std::uint64_t selections() const noexcept { return selections_; }
    // Puts the selected tracks into a new Group, and selects that (GRP-2).
    // Returns false if there are none, or a Return is among them.
    bool group_selection();
    [[nodiscard]] bool can_group() const;
    // Removes the selected Groups, and selects what was in them. Returns false
    // if there are none.
    bool ungroup_selection();
    [[nodiscard]] bool can_ungroup() const;
    // Deletes the selected clips, tracks or Scene (the selection is then none).
    // Returns false if nothing of the Grid is selected.
    bool delete_selection();
    // Duplicates the selected clips (each into the next empty Slot below it: false
    // with nothing changed if there is none), tracks or Scene, and selects the
    // copies. Returns false if nothing was duplicated.
    bool duplicate_selection();
    // ---- Recording into Slots (GRID-72 to GRID-79), which the session's SlotRecorder does.
    void set_slot_recorder(SlotRecorder* slots, SlotNotes* notes) noexcept
    {
        slots_ = slots;
        notes_ = notes;
    }
    // Add notes, on the MIDI clip of an armed track (GRID-76): on or off.
    void press_add_notes(std::size_t track, std::size_t scene);
    // The control of an empty Slot: take_remark() says why nothing happened.
    void press_record(std::size_t track, std::size_t scene);
    // Its stop mark, which the control stands in place of.
    [[nodiscard]] bool has_stop_mark(std::size_t track, std::size_t scene) const;
    // Then stop, of what is recorded there or waits to be; none if nothing is.
    [[nodiscard]] std::optional<bool> then_stops(std::size_t track, std::size_t scene) const;
    void set_then_stops(std::size_t track, std::size_t scene, bool stops);
    // Record Scene, on the Scene that is selected or whose Slot is: begins, or ends it.
    [[nodiscard]] bool can_record_scene() const;
    void record_selected_scene();
    // Record into the next empty Slot, on the tracks that are selected.
    void record_below();

    // Launches the selected clip, Group's Slot or Scene, or presses the record control of an
    // empty Slot. Returns false if nothing is selected or the Slot can do nothing.
    bool launch_selection();
    [[nodiscard]] bool can_launch_selection() const;

    // The launch control of a Slot goes down, and up again wherever the selection is by
    // then: what that does is up to the clip's launch mode (GRID-30). A Group's launches
    // when it goes down. Only one is down at a time.
    void press_launch(std::size_t track, std::size_t scene);
    void release_launch();
    [[nodiscard]] bool launch_is_pressed() const noexcept { return pressed_.has_value(); }
    // The same for what is selected, with a key; a Scene launches when it goes down.
    bool press_launch_selection();

    // Launches a filled Slot's clip, whatever its mode (GRID-3, GRID-35); does nothing for an empty one. A
    // Group's launches and stops its tracks as the Scene would (GRP-6), empty or
    // not.
    void launch(std::size_t track, std::size_t scene);
    // A Scene's launch control (GRID-10): launches every clip in its row and
    // stops the tracks whose Slot in it is empty, all on the same boundary.
    void launch_scene(std::size_t scene);
    // For what pads do: a Scene was launched by one, and an empty Slot pressed, which as with
    // the mouse is its record control, or else its stop mark (GRID-80, GRID-40). Where blocks of
    // pads go from is told to the engine too, so this is to be called often.
    void follow_pads();
    // What a pad shows of its Slot or Scene (MAP-13). A Group's Slot and a Scene are what the
    // tracks have there, the last of these that one of them has.
    enum class PadState : std::uint8_t { empty, filled, waiting, playing, recording };
    [[nodiscard]] PadState pad_state(std::size_t track, std::size_t scene) const;
    [[nodiscard]] PadState pad_state(std::size_t scene) const;
    // Of each pad of the mapping, in their order; none for one that has no Slot or Scene.
    [[nodiscard]] std::vector<std::optional<PadState>>
    pad_states(const engine::PadMapping& mapping) const;
    // Whether launching the Scene that is selected moves the selection to the next
    // (GRID-43).
    void set_selects_next_scene(bool on) noexcept { selects_next_scene_ = on; }
    // A clip of the Scene waits for its boundary.
    [[nodiscard]] bool scene_pending(std::size_t scene) const;
    // How long until the first of those starts, as SlotView::pending_left.
    [[nodiscard]] std::string scene_pending_left(std::size_t scene) const;
    // It has clips, and all of them play.
    [[nodiscard]] bool scene_plays(std::size_t scene) const;
    // Something plays, or waits to start or to stop, on the track or in the Group.
    [[nodiscard]] bool track_plays(std::size_t track) const;
    [[nodiscard]] bool track_waits(std::size_t track) const;
    [[nodiscard]] bool is_muted(std::size_t track) const;

    // Moves the clip that plays on the selected track, or in the selected Slot's, `steps` steps
    // of the global launch quantization, or 1/16 notes without any, on or with a minus back
    // (GRID-50). Launching it again undoes that; it is no edit.
    void nudge_playing(int steps);
    [[nodiscard]] bool can_nudge() const;
    // Launches the clip from `place` in it (GRID-51), see Engine::launch_clip_from(). For one
    // on the Timeline the transport goes to where it first plays that, and plays; nothing
    // happens if it does not play it.
    void play_clip_from(engine::TrackId track, engine::ClipId clip, double place);

    // Stops every track's clip (GRID-42).
    void stop_all();
    // Silences everything at once (TR-14), and switches off each Freeze that is on, in one
    // undo step.
    void stop_all_sound();
    // Empties the effects of what is selected: tracks, or Main (SIG-6).
    void clear_sound_of_selection();
    // Drops what waits (GRID-41): everywhere, on a track or a Group's, or of a Scene.
    void cancel_launches();
    void cancel_launch(std::size_t track);
    void cancel_scene_launch(std::size_t scene);
    // An empty Slot's stop mark (GRID-40).
    void set_stop_mark(std::size_t track, std::size_t scene, bool on);
    // A track's stop control (GRID-3); a Group's stops all its tracks (GRP-6).
    void stop(std::size_t track);

    // The Project's global launch quantization (TR-10).
    [[nodiscard]] engine::LaunchQuantization launch_quantization() const noexcept
    {
        return project_.launch_quantization();
    }
    void set_launch_quantization(engine::LaunchQuantization quantization);
    // Whether Next Actions happen in this Project (NEXT-9).
    [[nodiscard]] bool next_actions() const noexcept { return project_.next_actions(); }
    void set_next_actions(bool on);
    // What a Next Action can do (NEXT-3), with a jump to each Scene, as the UI words it.
    struct NextChoiceItem {
        std::string name;
        engine::NextAction::Choice choice;
    };
    [[nodiscard]] std::vector<NextChoiceItem> next_choices() const;

    // A filled Slot's clip's launch mode (GRID-30).
    void set_clip_launch_mode(std::size_t track, std::size_t scene, engine::LaunchMode mode);

    // A filled Slot's clip's launch quantization (TR-11): empty for Global.
    // Throws std::invalid_argument for an empty Slot.
    [[nodiscard]] std::optional<engine::LaunchQuantization>
    clip_launch_quantization(std::size_t track, std::size_t scene) const;
    void set_clip_launch_quantization(std::size_t track, std::size_t scene,
                                      std::optional<engine::LaunchQuantization> quantization);

    // The tracks selected, a clip's or a Slot's not among them.
    [[nodiscard]] std::vector<engine::TrackId> selected_track_ids() const;
    // Puts copies of tracks of `from`, the Project as it was, after the last one selected,
    // or else after the others, and selects them (PRJ-42).
    void paste_tracks(const engine::Project& from, const std::vector<engine::TrackId>& tracks,
                      const PluginStateOf& state_of);

private:
    engine::StretchMode default_stretch_mode_ = engine::StretchMode::high_quality;
    bool reference_media_in_place_ = false;
    engine::MidiFileNotes midi_files_ = engine::MidiFileNotes::plain;
    bool selects_next_scene_ = false;
    [[nodiscard]] std::string unused_track_name(const std::string& prefix) const;
    // Each with what it holds, as one step.
    std::vector<engine::TrackId> duplicate_tracks(const std::vector<engine::TrackId>& tracks);
    // Puts a copy after it, within an edit, its plugins in the state of the originals'.
    engine::TrackId copy_track(engine::TrackId track);
    // Lets the plugins of the copy, and of what it holds, start as the original's are.
    void start_track_plugins(const engine::Project& from, engine::TrackId original,
                             engine::TrackId copy, const PluginStateOf& state_of);

    enum class Target { none, track, scene, slot, main };
    // Every change of the selection goes through this: it tells the engine which
    // track is selected, for a monitor on Auto (TRK-11).
    void select(Target target) noexcept;
    Target target_ = Target::none;
    std::uint64_t selections_ = 0;
    engine::TrackId selected_track_{};
    std::vector<engine::ClipId> timeline_clips_;
    // With Target::slot: the Slots selected besides selected_track_ and selected_scene_.
    std::vector<std::pair<engine::TrackId, engine::SceneId>> more_slots_;
    std::optional<std::pair<engine::TrackId, engine::SceneId>> slots_end_;
    void select_slots(const std::vector<SlotPlace>& slots, SlotPlace shown);
    std::string carry_each(const std::vector<std::pair<SlotPlace, SlotPlace>>& ways, bool copy);
    bool duplicate_slots(const std::vector<SlotPlace>& slots);
    // What a drag of the track moves.
    [[nodiscard]] std::vector<engine::TrackId> dragged_with(std::size_t track) const;
    std::vector<engine::TrackId> selected_tracks_; // in no order, with selected_track_
    void select_track_ids(std::vector<engine::TrackId> tracks);
    engine::SceneId selected_scene_{};
    std::optional<std::pair<engine::TrackId, engine::ClipId>> pressed_; // its launch control

    ProjectEditor& editor_;
    // "Something is being recorded there", if it is.
    [[nodiscard]] std::string why_not_there(std::size_t track, std::size_t scene) const;
    void move_on_from_scene(std::size_t scene);
    void show_recording(SlotView& view, std::size_t track, std::size_t scene) const;

    SlotRecorder* slots_ = nullptr;
    SlotNotes* notes_ = nullptr;
    std::string remark_; // take_remark()
    engine::Project& project_;
    engine::Engine& engine_;
    std::function<engine::DestinationSurroundings()> around_;
    // The automation that came along with a clip of the Timeline is its Clip Automation now
    // (CLA-5). Returns how much of it the track does not have.
    std::size_t take_automation(const CopiedClips::Row& row, const engine::TimelineClip& clip,
                                engine::ClipId put, engine::TrackId track);
};

} // namespace evenflow::app
