// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/grooves_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/groove.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/note_makers.hpp>
#include <evenflow/engine/note_tools.hpp>
#include <evenflow/engine/scales.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace evenflow::app {

// The note editor of the selected MIDI clip (UI-4, MID-20, MID-21), without
// widgets: time runs across and pitch down, with a keyboard strip at the left
// and a velocity lane under the notes.
//
// It works in pixels of the note area, whose top left is (0, 0): the view
// tells it the size, passes on the wheel and the double-clicks, and draws what
// the queries return. The keyboard strip and the lane share the note area's
// time axis, so their x is the same.
//
// What is shown and edited is the clip selected in the Grid. A new clip starts
// zoomed to fit its length, scrolled to its notes (or middle C); the view's
// scroll and zoom are then the user's until another clip is selected.
//
// Notes are selected (MID-22) and moved, copied and resized (MID-23..25) with
// the mouse as a gesture: press, drag, release. The model keeps the gesture and
// shows where the notes would land while it goes on (landing_notes()); the
// Project is edited once, on release. The selection is a set of notes named by
// pitch and start, which are never the same for two notes of a clip (MID-3), so
// it survives edits that change the notes' indices; notes that are gone from
// the clip drop out of it, and a different clip starts with none.
//
// An edit finds the clip by the Target (its id and the Project's generation)
// when it is made, so a double-click that was meant for a clip that has since
// gone, or for another Project, does nothing and says so. Each edit is one
// Project edit, handed to the engine at once (RT-2) so it sounds from the
// clip's next pass, and leaves the Project with unsaved changes; and each is
// one undo step (PRJ-30): a drag of many notes is one, made on release. None throws;
// each returns an empty message, or one for the user saying why nothing came
// of it.
//
// Snapping (MID-26): the grid step is the zoom's (the default) or one the user
// chose, a note value from 1/1 to 1/64, straight or triplet. A move or a
// resize goes by whole steps from where the pointer was pressed, so each note
// keeps its own offset from the grid. Snapping can be turned off, and a
// gesture can ignore it by holding a modifier (the `free` argument): moves and
// resizes then go by single ticks, and a double-click adds its note where it
// was made, not on the grid step before it (the note is still one step long).
// The arrow keys move by steps whatever snapping says. The choice is the
// editor's, kept while the app runs and not saved in the Project.
//
// Velocity (MID-27) is changed by a gesture on a handle in the lane, or by
// one on the note itself, which move every selected note's velocity by the
// same amount, clamped to 1..127; or by setting the selected notes to a value.
// Like a move, it is one Project edit, made on release.
//
// Preview (MID-28), off by default, plays a note through the track's Instrument
// or MIDI output (Engine::preview_note(), a fixed short note) when one is added,
// pressed, or, as its edit is made, moved, copied or given a new velocity (at
// most a handful of notes of a group). It sounds whether or not the transport
// runs, and changes nothing in the Project.
//
// UI thread only. The session and the engine must outlive it.
class NoteEditorModel {
public:
    using Target = ClipModel::Target;
    using Tick = engine::Tick;

    NoteEditorModel(ProjectSession& session, engine::Engine& engine, GroovesModel& grooves);

    // A rectangle of the note area, in pixels.
    struct Rect {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        friend bool operator==(const Rect&, const Rect&) noexcept = default;
    };

    struct Result {
        std::string message;
        // What to repaint in the note area, in pixels; empty if nothing
        // changed. The velocity lane has the same columns.
        std::optional<Rect> dirty;
    };

    // The height of a pitch's row, and the pitches: 0 to 127, the highest at
    // the top.
    static constexpr int row_height = 12;
    static constexpr int pitch_count = 128;
    // A new note's velocity (MID-21).
    static constexpr std::uint8_t default_velocity = 100;
    // The narrowest a note is drawn and hit, so a very short one can be
    // reached.
    static constexpr int min_note_width = 4;
    // Notes are drawn and the grid is laid out at least this wide per step.
    static constexpr int min_step_width = 48;

    // The note area's size. Zoom is kept to fit the clip until the user zooms.
    void set_size(int width, int height);
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }

    // The clip shown.
    struct View {
        // False unless the selected slot holds a MIDI clip.
        bool shown = false;
        Target target;
        std::string name;
        Tick length = 0;
        Tick region_start = 0;
        Tick region_end = 0;
        engine::TimeSignature signature;
        std::size_t note_count = 0;
        std::optional<engine::Colour> colour; // the clip's, or its track's
        std::optional<engine::Scale> scale; // NOTE-9
        std::optional<engine::GrooveUse> groove{}; // GRV-3
        friend bool operator==(const View&, const View&) noexcept = default;
    };
    [[nodiscard]] const View& view() const noexcept { return view_; }

    // Follows the selection and the Project. Call regularly. True if the clip
    // shown, its notes, its region or its length have changed since the last
    // call, so the view should repaint. (The view's own scroll, zoom and size
    // are reported by the calls that change them.)
    bool refresh();

    // ---- Scroll and zoom ---------------------------------------------------

    // Moves the view by pixels: right and down are positive. Stays inside the
    // clip and the pitches. True if it moved.
    bool scroll_by(int dx, int dy);
    // Zooms time by `factor` (above 1 zooms in), keeping the tick under
    // `anchor_x` where it is. Between the whole clip fitting and a 1/64 note
    // being 64 pixels wide. True if it changed.
    bool zoom_by(double factor, int anchor_x);
    // Fits the whole clip across the area.
    bool fit();

    // The wheel: along time with `horizontal`, in pitch otherwise, or zoomed
    // with `zoom`. `delta` is in wheel notches (positive away from the user).
    bool wheel(double delta, bool horizontal, bool zoom, int anchor_x);

    [[nodiscard]] double ticks_per_pixel() const noexcept { return ticks_per_pixel_; }

    // ---- Where things are --------------------------------------------------

    [[nodiscard]] int x_of(Tick tick) const;
    [[nodiscard]] Tick tick_at(int x) const;
    // Plays the clip from the place at x (GRID-51), on the nearest step of the grid while
    // snapping is on, at the next boundary of the global launch quantization.
    Result play_from(const Target& target, int x, bool free);
    // The top of a pitch's row.
    [[nodiscard]] int y_of(int pitch) const;
    // The pitch whose row holds y, if there is one.
    [[nodiscard]] std::optional<int> pitch_at(int y) const;

    // The grid step (MID-26): the one the user chose, or by default a note
    // value, from a whole note to a sixty-fourth, that follows the zoom so it
    // stays at least min_step_width wide. This is the one place the step is
    // chosen.
    [[nodiscard]] Tick grid_step() const;
    [[nodiscard]] static Tick step_for(double ticks_per_pixel);

    // What the user chose: `division` 0 follows the zoom; otherwise a note
    // value, 1 (a whole note) to 64, a power of two, and `triplet` makes it
    // two thirds as long (three in the time of two).
    struct Grid {
        int division = 0;
        bool triplet = false;
        friend bool operator==(const Grid&, const Grid&) noexcept = default;
    };
    // Every choice, in the order a menu lists them: follow zoom, then from 1/1
    // to 1/64, each straight and then triplet.
    [[nodiscard]] static std::vector<Grid> grid_choices();
    // "Follow zoom", "1/16", "1/16T".
    [[nodiscard]] static std::string grid_name(const Grid& grid);
    // The step of a choice that does not follow the zoom, in ticks; 0 for one
    // that does.
    [[nodiscard]] static Tick step_of(const Grid& grid) noexcept;
    // False, changing nothing, if `grid` is not one of grid_choices().
    bool set_grid(const Grid& grid);
    [[nodiscard]] const Grid& grid() const noexcept { return grid_; }
    // Preview on or off (off by default).
    void set_preview(bool on) noexcept { preview_ = on; }
    [[nodiscard]] bool preview() const noexcept { return preview_; }
    // The most notes of a group that sound at once as an edit is made.
    static constexpr std::size_t max_previewed = 8;
    // Snapping on (the default) or off.
    void set_snap(bool on) noexcept { snap_ = on; }
    [[nodiscard]] bool snap() const noexcept { return snap_; }

    // A line of the time axis.
    struct GridLine {
        enum class Kind : std::uint8_t { bar, beat, step };
        int x = 0;
        Kind kind = Kind::step;
        // A bar's number, or "bar.beat" for a beat when there is room; else
        // empty.
        std::string label;
    };
    [[nodiscard]] std::vector<GridLine> grid_lines() const;

    // A row of the keyboard strip.
    struct KeyRow {
        int pitch = 0;
        int y = 0;
        bool black = false;
        // Where an octave starts ("C4" is middle C); else empty.
        std::string label;
        bool in_scale = false; // of a clip that has one
        bool root = false;
    };
    [[nodiscard]] std::vector<KeyRow> key_rows() const;
    [[nodiscard]] static bool black_key(int pitch) noexcept;

    // Which pitches have a row (NOTE-8): all, those of the clip's notes, or those of its scale.
    // A note beside the scale keeps its row all the same. Where there would be none, all have
    // one. Kept while the app runs.
    enum class Fold : std::uint8_t { none, used, scale };
    [[nodiscard]] Fold fold() const noexcept { return fold_; }
    void set_fold(Fold fold);

    // Where the clip, and the part of it that plays, end on the time axis.
    [[nodiscard]] int clip_end_x() const { return x_of(view_.length); }
    [[nodiscard]] int region_start_x() const { return x_of(view_.region_start); }
    [[nodiscard]] int region_end_x() const { return x_of(view_.region_end); }
    // Where the clip plays now, if it does.
    [[nodiscard]] std::optional<int> playing_x() const;

    // A note in view.
    struct NoteBox {
        Rect rect;
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        Tick start = 0;
        Tick length = 0;
        // Outside the part that plays, so it is drawn dimmed.
        bool silent = false;
        bool selected = false;
        bool off = false; // switched off (NOTE-3)
        std::uint8_t chance = 100; // NOTE-6
        std::uint8_t velocity_spread = 0;
        std::uint8_t repeats = 1;
        std::uint16_t group = 0; // NOTE-7
        engine::NoteCurves curves{}; // MPE-4
        // Being moved by a drag, so it will not be here when it ends (its
        // landing_notes() are): drawn faint.
        bool lifted = false;
    };
    // ---- Grooves (GRV-2 to GRV-5) ----------------------------------------------------

    [[nodiscard]] GroovesModel& grooves() const noexcept { return grooves_; }
    // What the shown clip has, and its name; none.
    [[nodiscard]] const std::optional<engine::GrooveUse>& groove() const noexcept
    {
        return view_.groove;
    }
    [[nodiscard]] std::string groove_name() const;
    [[nodiscard]] const engine::Groove* its_groove() const; // as the Project has it
    // Gives it one, with the amounts it had, or none.
    Result set_groove(const Target& target, const std::optional<engine::Groove>& groove);
    // Changes its amounts, by a drag as one step.
    Result change_groove(const Target& target, const engine::GrooveUse& use,
                         app::Gesture gesture = {});
    Result write_groove(const Target& target);
    // Takes one from the clip against a grid into the user's folder, named after both.
    Result take_groove(const Target& target, const Grid& grid);
    // Where the notes in sight are heard with it, but for what is random.
    [[nodiscard]] std::vector<Rect> heard_outlines() const;

    // The notes that touch the note area, in the clip's order. Cost is the
    // notes up to the right edge, not the clip's whole length of drawing.
    [[nodiscard]] std::vector<NoteBox> visible_notes() const;

    // How tall a velocity's bar is in a lane `lane_height` high: from a
    // couple of pixels to the lane's height.
    [[nodiscard]] static int velocity_bar_height(int velocity, int lane_height) noexcept;
    // What the bars under the notes are (UI-161). A drag of one changes that.
    enum class Lane : std::uint8_t { velocity, chance };
    void set_lane(Lane lane) { lane_ = lane; }
    [[nodiscard]] Lane lane() const noexcept { return lane_; }
    [[nodiscard]] int lane_bar_height(const NoteBox& note, int lane_height) const noexcept;

    // The notes of other clips behind these (NOTE-11): of those of the Scene, or that the
    // Timeline plays at the same time, as they are heard while this one goes through once.
    void show_behind(bool shown) { behind_ = shown; }
    [[nodiscard]] bool shows_behind() const noexcept { return behind_; }
    // Those in the note area. They cannot be clicked.
    [[nodiscard]] std::vector<Rect> notes_behind() const;

    // Which part of a note a point is on (MID-24): its left or right edge,
    // a few pixels wide each (less on a very short note), or the rest of it.
    enum class Hit : std::uint8_t { none, body, left_edge, right_edge };
    static constexpr int edge_width = 6;
    [[nodiscard]] Hit hit_at(int x, int y) const;

    // ---- Selection (MID-22) ---------------------------------------------------

    [[nodiscard]] std::size_t selected_count() const noexcept { return selection_.size(); }
    // Selects every note of the clip, or none. `dirty` is the note area when
    // the selection changed.
    Result select_all(const Target& target);
    Result clear_selection(const Target& target);
    // For the keys (UI-64). Selects alone the note after the selected ones, or before them,
    // from left to right and up; the first or the last if none is. It comes into view.
    Result select_next(const Target& target, bool back);
    // Moves the ends of the selected notes by steps of the grid (MID-24).
    Result lengthen(const Target& target, int steps);
    // Adds a note where the last of the selected ones ends, of its pitch, and selects it:
    // the first of a clip is at its start, in the middle of the pitches in view.
    Result add_next(const Target& target);

    // ---- Moving, copying and resizing (MID-23..25) ------------------------------
    //
    // A gesture is press, drag... and release, or cancel. `x` and `y` are in the
    // note area. A drag moves by whole grid steps from each note's own start
    // (MID-26), so loose timing survives, and by whole semitones; the whole
    // group stops where one of its notes reaches the clip's start or end or
    // pitch 0 or 127, flush against it. It starts after the pointer has gone a
    // few pixels, so a click is not a nudge.
    //
    //  - Press on a note: it is selected alone unless it already is selected (a
    //    click that does not drag then selects it alone on release); with
    //    `extend`, it is added to the selection or taken out of it instead, and
    //    no gesture starts. Pressed on its left or right edge, the drag
    //    resizes: every selected note's start (left edge) or end (right edge)
    //    moves by the same amount, and each keeps at least a tick of length.
    //    Pressed on its body, the drag moves every selected note, or, with
    //    `copy` held, copies them (the copies are then the selection).
    //  - Press on empty space: clears the selection (not with `extend`), and
    //    the drag selects the notes the rectangle touches, added to the
    //    selection with `extend`.
    //
    // A move that lands on notes of the same pitch cuts them as MID-25 says
    // (one engine edit, Project::place_midi_notes()).
    Result press(const Target& target, int x, int y, bool extend);
    Result drag(int x, int y, bool copy, bool free = false);
    // Ends the gesture, making the edit if there is one.
    Result release(int x, int y, bool copy, bool free = false);
    // Ends the gesture without an edit. True if there was one.
    bool cancel();
    [[nodiscard]] bool dragging() const noexcept;
    // The rectangle being dragged on empty space, within the note area.
    [[nodiscard]] std::optional<Rect> selection_rect() const;
    // Where the notes of a move, copy or resize that is going on would land,
    // before they cut anything; empty otherwise.
    [[nodiscard]] std::vector<NoteBox> landing_notes() const;

    // Moves the selected notes by `steps` grid steps and `semitones`, as the
    // arrow keys do (an octave is 12 semitones), within the same limits.
    Result nudge(const Target& target, int steps, int semitones);
    // Deletes the selected notes (and never the clip). `step` names it among the undo steps.
    Result delete_selected(const Target& target, const char* step = "Delete Notes");
    // The selected notes, to be pasted here or in another clip (NOTE-12).
    [[nodiscard]] std::vector<engine::MidiNote> selected_notes() const;
    // Puts `notes` behind the selected ones, or where they were if none is, and selects them.
    // Those that do not fit before the clip's end are left out, and the message says so.
    Result paste(const Target& target, const std::vector<engine::MidiNote>& notes);
    Result duplicate_selected(const Target& target);
    // Sets the clip's start and end around the selected notes, to lines of the grid (TED-8).
    Result crop(const Target& target);

    // ---- Tools for several notes (NOTE-1 to NOTE-4) ------------------------------
    //
    // On the selected notes, or all of the clip where none is; each is one undo step, and what
    // it made is then selected if something was. How they work is the editor's, kept while the
    // app runs.

    struct Quantize {
        Grid to{.division = 16, .triplet = false}; // one of quantize_grids()
        bool starts = true;
        bool ends = false;
        int strength = 100; // in percent
        int swing = 50; // in percent, to 75
        int leave = 0; // what is so near to a step stays, in percent of one, to 50
        friend bool operator==(const Quantize&, const Quantize&) = default;
    };
    // From 1/4 to 1/64, each straight and then triplet.
    [[nodiscard]] static std::vector<Grid> quantize_grids();
    [[nodiscard]] const Quantize& quantizing() const noexcept { return quantize_; }
    // Held to what each can be; a grid that is none of quantize_grids() is not taken.
    void set_quantizing(const Quantize& how);
    Result quantize(const Target& target);

    struct Humanize {
        int milliseconds = 10; // at most, to 30
        int velocities = 10; // at most, to 30
        friend bool operator==(const Humanize&, const Humanize&) = default;
    };
    [[nodiscard]] const Humanize& humanizing() const noexcept { return humanize_; }
    void set_humanizing(const Humanize& how);
    // At random, each time otherwise.
    Result humanize(const Target& target);

    // Whether all of them are off. Switched, they all are, or none is.
    [[nodiscard]] bool all_off() const;
    Result switch_off(const Target& target, bool off);
    // Their bend, pressure and slide (MPE-4).
    [[nodiscard]] bool has_expression() const;
    Result clear_expression(const Target& target);
    Result thin_expression(const Target& target, double tolerance);
    // Whether a note of the clip is selected.
    [[nodiscard]] bool is_selected(const engine::MidiNote& note) const
    {
        return selection_.contains(key_of(note));
    }
    // What is left to chance (NOTE-6, NOTE-7).
    // A drag of a slider is one undo step.
    Result set_chance(const Target& target, int percent, app::Gesture drag = {});
    Result set_velocity_spread(const Target& target, int spread, app::Gesture drag = {});
    Result set_repeats(const Target& target, int repeats, app::Gesture drag = {});
    Result group(const Target& target, bool together);
    // What all that the tools work on have, if they have the same.
    struct Odds {
        std::optional<int> chance;
        std::optional<int> velocity_spread;
        std::optional<int> repeats;
        bool grouped = false; // at least one of them
    };
    [[nodiscard]] Odds odds() const;
    // Cuts those that sound at x of the note area, on the nearest line of the grid while
    // snapping is on.
    Result split_at(const Target& target, int x, bool free = false);
    static constexpr int most_parts = 16;
    Result split_into(const Target& target, int parts);
    // Over gaps too if the notes were selected.
    Result join(const Target& target);

    // ---- Scale and transforms (NOTE-5, NOTE-9) -----------------------------------
    //
    // As the tools. Where a note would leave the pitches there are, nothing is done.

    Result set_scale(const Target& target, const std::optional<engine::Scale>& scale);
    // What new clips take over.
    [[nodiscard]] std::optional<engine::Scale> project_scale() const;
    Result set_project_scale(const std::optional<engine::Scale>& scale);
    Result fit_to_scale(const Target& target);

    Result transpose(const Target& target, int semitones);
    Result transpose_in_scale(const Target& target, int steps);
    // Around a pitch, or without one so that they keep their highest and lowest pitch.
    Result turn_over(const Target& target, std::optional<int> pitch = std::nullopt);
    // The selected notes within the time they take; or the whole clip, with its controllers
    // and what of it plays.
    Result reverse(const Target& target);
    // `times` / `parts` as long, from the first of the selected notes on; or the whole clip.
    Result stretch(const Target& target, int times, int parts);
    Result make_legato(const Target& target);
    // What the MIDI effects of the clip's track make of it, as a clip of its own in the next
    // empty Slot below it (MFX-4).
    Result notes_to_clip(const Target& target);
    Result set_lengths(const Target& target, Tick length);
    Result change_velocities(const Target& target, int percent, int more);
    // Along a line from one value to another; without them from the first note's to the last's.
    struct Line {
        int first = engine::MidiNote::min_velocity;
        int last = engine::MidiNote::max_velocity;
    };
    Result draw_velocities(const Target& target, std::optional<Line> line = std::nullopt);

    // ---- Making notes (NOTE-10) ----------------------------------------------------
    //
    // In the time that the selected notes take, in whole steps of the grid that is made on, or
    // without any in all that the clip plays. The made notes are then the selected ones. Made
    // again before anything else is done with them, others take their place, in the same time
    // and as the same undo step.
    //
    // The scale is the clip's, or the Project's; a line without either has every pitch.

    // The settings of the next one, kept while the app runs.
    engine::MakeRhythm rhythm_settings;
    engine::MakeLine line_settings;
    engine::MakeChords chord_settings;
    Result make_rhythm(const Target& target);
    Result make_line(const Target& target); // another one each time
    Result make_chords(const Target& target);

    // ---- Edits -------------------------------------------------------------


    // What a double-click at (x, y) of the note area does (MID-21): on a note,
    // deletes it; on empty space, adds a note there, one grid step long at the
    // default velocity, starting on the grid step it is in.
    //
    // A new note never changes another: if its step starts in an earlier note
    // of the same pitch it starts where that ends, and it ends where the next
    // one of that pitch starts, or where the clip does, if that is sooner.
    // Where there is no room, or the click is past the clip's end, nothing is
    // added and the message says so.
    Result double_click(const Target& target, int x, int y, bool free = false);

    // ---- Velocity (MID-27) ----------------------------------------------------------
    //
    // Pressing a handle in the lane, or a note with the velocity modifier, then
    // dragging up or down and releasing is a gesture like the others (drag()
    // and release() go on with it; `y` is the lane's for the first, the note
    // area's for the second). The pressed note joins the selection unless it is
    // in it already, and the selected notes' velocity changes by the amount
    // the pointer has moved, clamped for each note to 1..127: the notes are
    // shown with it while it lasts (visible_notes()), and the edit is made on
    // release. A lane `lane_height` tall draws the bar of velocity 127 that
    // tall, less two pixels.
    Result press_lane(const Target& target, int x, int y, int lane_height);
    Result press_note_velocity(const Target& target, int x, int y);
    // Sets every selected note's velocity to `value`, clamped to 1..127.
    Result set_velocity(const Target& target, int value);
    // The velocity the selected notes share, if there are any and they agree.
    [[nodiscard]] std::optional<int> selected_velocity() const;
    // How many notes are selected, and which: "2 notes chosen: A#4 and C#5"; empty for none.
    [[nodiscard]] std::string selection_text() const;

private:
    struct Place {
        engine::TrackId track{};
        const engine::MidiClip* clip = nullptr;
    };
    struct Key {
        std::uint8_t pitch = 0;
        Tick start = 0;
        friend auto operator<=>(const Key&, const Key&) noexcept = default;
    };
    [[nodiscard]] static Key key_of(const engine::MidiNote& note) noexcept
    {
        return {note.pitch, note.start};
    }
    struct Gesture {
        enum class Kind : std::uint8_t { none, rubber, move, resize_left, resize_right, velocity };
        Kind kind = Kind::none;
        Target target;
        int press_x = 0;
        int press_y = 0;
        int x = 0;
        int y = 0;
        // Where the press was, in ticks, and the pitch pressed.
        double press_tick = 0.0;
        int press_pitch = 0;
        bool started = false;
        bool extend = false;
        bool copy = false;
        bool free = false;
        // For a velocity gesture: the velocity the pointer's pixels are worth.
        double velocity_per_pixel = 1.0;
        bool chance = false; // it changes that instead
        // A press on a selected note: if it does not drag, selects only it.
        std::optional<Key> collapse_to;
        std::set<Key> before;
    };
    // What a gesture or a key does to the selected notes.
    struct Change {
        Tick dt = 0;
        int dp = 0;
        // For a resize: the start moves (left) or the end does.
        Gesture::Kind kind = Gesture::Kind::move;
    };
    [[nodiscard]] Change change_of(const engine::MidiClip& clip, const Gesture& gesture) const;
    [[nodiscard]] Change clamped(const engine::MidiClip& clip, Gesture::Kind kind, Tick dt,
                                 int dp) const;
    [[nodiscard]] std::vector<engine::NotePlacement> placements_for(const engine::MidiClip& clip,
                                                                    const Change& change) const;
    [[nodiscard]] Result apply(const Place& place, const Change& change, bool copy);
    // Where what is put behind the selected notes starts; one of them at least is.
    [[nodiscard]] Tick behind_selected(const engine::MidiClip& clip) const;
    [[nodiscard]] Result put(const Target& target, const std::vector<engine::MidiNote>& notes,
                             const char* step);
    [[nodiscard]] std::optional<Place> usable(const Target& target) const;
    [[nodiscard]] std::optional<engine::Scale> scale_to_make_in() const;
    [[nodiscard]] Result
    make(const Target& target, const char* step_name, Tick step,
         const std::function<std::vector<engine::MidiNote>(Tick from, Tick to)>& maker);
    // The rows from the top down, as fold() has them.
    void place_rows();
    [[nodiscard]] int row_of(int pitch) const;
    // What `change` does to the Project, as one undo step on the clip.
    [[nodiscard]] Result work_on_clip(const Target& target, const char* step,
                                      const std::function<void(engine::Project&)>& change,
                        app::Gesture gesture = {});
    // The indices of those that the tools work on.
    [[nodiscard]] std::vector<std::size_t> worked_on(const engine::MidiClip& clip) const;
    // One undo step with what `change` makes of the clip and those.
    [[nodiscard]] Result
    work(const Target& target, const char* step,
         const std::function<engine::ChangedNotes(const engine::MidiClip& clip,
                                                  std::span<const std::size_t> chosen)>& change,
         app::Gesture drag = {});
    [[nodiscard]] Result whole_area() const;
    void select_in_rectangle(const engine::MidiClip& clip);
    [[nodiscard]] Rect rubber_rect() const;
    [[nodiscard]] int velocity_change(const Gesture& gesture) const;
    [[nodiscard]] Result begin_velocity(const Target& target, const Key& key, int y,
                                        double velocity_per_pixel);
    [[nodiscard]] Result finish_velocity(const Place& place, int delta, bool chance);
    void audition(engine::TrackId track, const engine::MidiNote& note) const noexcept;
    void audition(engine::TrackId track,
                  const std::vector<engine::NotePlacement>& placements) const noexcept;
    [[nodiscard]] bool snaps(bool free) const noexcept { return snap_ && !free; }

    [[nodiscard]] std::optional<Place> find(const Target& target) const;
    [[nodiscard]] static std::uint64_t fingerprint(const engine::MidiClip& clip) noexcept;
    [[nodiscard]] double fit_ticks_per_pixel() const;
    [[nodiscard]] double min_ticks_per_pixel() const;
    [[nodiscard]] double max_scroll_x() const;
    [[nodiscard]] double max_scroll_y() const;
    void clamp_view();
    void reset_for_new_clip(const engine::MidiClip& clip);
    void centre_on_pitch();
    [[nodiscard]] const engine::MidiClip* clip_now() const;
    [[nodiscard]] std::optional<std::size_t> note_index_at(const engine::MidiClip& clip, int x,
                                                           int y) const;
    [[nodiscard]] NoteBox box_of(const engine::MidiNote& note) const;
    [[nodiscard]] Result add_note(const Place& place, int x, int y, bool free);
    [[nodiscard]] Result add_note(const Place& place, int pitch, engine::Tick at, bool free);
    void reveal(const engine::MidiNote& note);
    [[nodiscard]] Result remove_note(const Place& place, std::size_t index);

    ProjectSession& session_;
    engine::Engine& engine_;
    int width_ = 0;
    int height_ = 0;
    View view_;
    std::uint64_t fingerprint_ = 0;
    // The tick at the left edge, and the pixel at the top of pitch 127's row.
    double scroll_x_ = 0.0;
    double scroll_y_ = 0.0;
    double ticks_per_pixel_ = 1.0;
    // Whether the zoom still fits the clip: it then follows the area's width.
    bool fitted_ = true;
    // The pitch a new clip is centred on, once the area has a height.
    std::optional<double> centre_pitch_;
    std::set<Key> selection_;
    Grid grid_;
    Quantize quantize_;
    Fold fold_ = Fold::none;
    Lane lane_ = Lane::velocity;
    GroovesModel& grooves_;
    bool behind_ = false;
    // The notes made last, for another try.
    struct Made {
        Target target;
        std::vector<engine::MidiNote> before; // of the clip
        engine::ChangedNotes after{};
        Tick from = 0;
        Tick to = 0;
        app::Gesture step = app::Gesture::start();
    };
    std::optional<Made> made_;
    std::uint64_t lines_ = 0; // made so far
    std::vector<std::uint8_t> rows_; // the pitches that have one
    Humanize humanize_;
    std::mt19937_64 random_{std::random_device{}()};
    bool snap_ = true;
    bool preview_ = false;
    Gesture gesture_;
};

} // namespace evenflow::app
