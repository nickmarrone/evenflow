// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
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
// An edit finds the clip by the Target (its id and the Project's generation)
// when it is made, so a double-click that was meant for a clip that has since
// gone, or for another Project, does nothing and says so. Each edit is one
// Project edit, handed to the engine at once (RT-2) so it sounds from the
// clip's next pass, and leaves the Project with unsaved changes. None throws;
// each returns an empty message, or one for the user saying why nothing came
// of it.
//
// UI thread only. The session and the engine must outlive it.
class NoteEditorModel {
public:
    using Target = ClipModel::Target;
    using Tick = engine::Tick;

    NoteEditorModel(ProjectSession& session, engine::Engine& engine);

    // A rectangle of the note area, in pixels.
    struct Rect {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        friend bool operator==(const Rect&, const Rect&) noexcept = default;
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
    // The top of a pitch's row.
    [[nodiscard]] int y_of(int pitch) const;
    // The pitch whose row holds y, if there is one.
    [[nodiscard]] std::optional<int> pitch_at(int y) const;

    // The grid step: a note value, from a whole note to a sixty-fourth, that
    // follows the zoom so it stays at least min_step_width wide. This is the
    // one place the step is chosen: the chooser of MID-26 replaces it.
    [[nodiscard]] Tick grid_step() const;
    [[nodiscard]] static Tick step_for(double ticks_per_pixel);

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
    };
    [[nodiscard]] std::vector<KeyRow> key_rows() const;
    [[nodiscard]] static bool black_key(int pitch) noexcept;
    [[nodiscard]] static std::string pitch_name(int pitch);

    // Where the clip, and the part of it that plays, end on the time axis.
    [[nodiscard]] int clip_end_x() const { return x_of(view_.length); }
    [[nodiscard]] int region_start_x() const { return x_of(view_.region_start); }
    [[nodiscard]] int region_end_x() const { return x_of(view_.region_end); }

    // A note in view.
    struct NoteBox {
        Rect rect;
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        Tick start = 0;
        // Outside the part that plays, so it is drawn dimmed.
        bool silent = false;
    };
    // The notes that touch the note area, in the clip's order. Cost is the
    // notes up to the right edge, not the clip's whole length of drawing.
    [[nodiscard]] std::vector<NoteBox> visible_notes() const;
    // The note under a point, the latest if several.
    [[nodiscard]] std::optional<NoteBox> note_at(int x, int y) const;

    // How tall a velocity's bar is in a lane `lane_height` high: from a
    // couple of pixels to the lane's height.
    [[nodiscard]] static int velocity_bar_height(int velocity, int lane_height) noexcept;

    // ---- Edits -------------------------------------------------------------

    struct Result {
        std::string message;
        // What to repaint in the note area, in pixels; empty if nothing
        // changed. The velocity lane has the same columns.
        std::optional<Rect> dirty;
    };

    // What a double-click at (x, y) of the note area does (MID-21): on a note,
    // deletes it; on empty space, adds a note there, one grid step long at the
    // default velocity, starting on the grid step it is in.
    //
    // A new note never changes another: if its step starts in an earlier note
    // of the same pitch it starts where that ends, and it ends where the next
    // one of that pitch starts, or where the clip does, if that is sooner.
    // Where there is no room, or the click is past the clip's end, nothing is
    // added and the message says so.
    Result double_click(const Target& target, int x, int y);

private:
    struct Place {
        engine::TrackId track{};
        std::size_t scene = 0;
        const engine::MidiClip* clip = nullptr;
    };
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
    [[nodiscard]] Result add_note(const Place& place, int x, int y);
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
};

} // namespace evenflow::app
