// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "carrying.hpp"
#include "back_button.hpp"
#include "grid_overview.hpp"
#include "crossfade_panel.hpp"
#include "next_panel.hpp"
#include "part_keys.hpp"
#include "shared_scroll.hpp"

#include <evenflow/app/controller_map_model.hpp>
#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/grid_columns.hpp>
#include <evenflow/app/grid_layout.hpp>
#include <evenflow/app/freeze_model.hpp>
#include <evenflow/app/browser_model.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/window_frame.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// The Grid (UI-50, UI-3): a column per track and a row per Scene, with a Slot
// where they cross; the names of the tracks above, each with a square that stops
// its clip (GRID-3); and the Scenes, which launch their row (GRID-10), at the left.
// The names of the Returns and of Main stay at the right while the tracks scroll,
// with the panel of the next change under them (UI-71, UI-74), and above it all is
// the strip of all tracks (UI-72). The mixer strips under it stand in the same
// columns: both work them out from the same plan (grid_columns.hpp), and share how
// far they are scrolled (SharedScroll).
//
// Editing (GRID-6), all by mouse:
//   - "+ Track" at the end of the strip adds an Audio or MIDI Track, a Group or a
//     Return, and the "+" over the Scenes a Scene. The Edit menu and a right-click on a track name, a Scene
//     control or a Slot give the actions for that thing: rename (also by
//     double-click), colour, move, duplicate, delete, and for a Slot its
//     launch quantization (TR-11) and import.
//   - Drag a track name sideways, or a Scene control up and down, to move it.
//   - Drag a clip to another Slot to move it, with Alt or Ctrl held to copy
//     it. A clip dropped on a Slot of the wrong kind is refused with a
//     message under the Grid.
//   - A Slot's left edge and a Scene's left edge launch it when pressed
//     (GRID-4); the rest of them selects, which is where dragging starts, so
//     moving a clip does not launch it. Clicking an empty Slot makes a MIDI
//     clip there, or asks for an audio file (drop one on a Slot too).
//   - The triangle on a Group's name folds it to its one column, and unfolds it
//     (GRP-5). A Group's Slot launches those of its tracks from its left edge,
//     and its Stop button stops them (GRP-6); it holds no clip.
//   - Selecting is by click; Delete, Duplicate and Launch act on the
//     selection (see the window's Edit menu for their shortcuts).
//
// The Grid can change under a menu, an editor, a file chooser or a drag that
// is open: each remembers the track, Scene or clip by id and looks it up when
// it acts, doing nothing if it is gone. The view follows tracks and Scenes
// being added, removed and moved, whoever does it.
//
// Errors are explained in the message line under the Grid, never in a dialog
// (UI-22). The model and the scroll must outlive the view.
class GridView final : public juce::Component,
                       public HasFocusWithin,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer,
                       private juce::ScrollBar::Listener,
                       private SharedScroll::Listener {
public:
    GridView(GridModel& model, ClipModel& clips, SharedScroll& scroll);
    ~GridView() override;

    GridView(const GridView&) = delete;
    GridView& operator=(const GridView&) = delete;
    GridView(GridView&&) = delete;
    GridView& operator=(GridView&&) = delete;

    // Large in Perform (UI-100), as the strips under it.
    void show_layout(WindowLayout layout);
    // The Timeline stands where the tracks and Scenes are (UI-120); the rest stays. The view of
    // it lies over timeline_area(), in this view's coordinates, and on down over the strips.
    void show_timeline(bool shown);
    [[nodiscard]] juce::Rectangle<int> timeline_area() const;
    // The switch *Grid | Timeline*, or something here that only the Grid can show. The window
    // sets these, and what the Timeline does for this view while it is shown: brings a row
    // into sight, says which are, and renames a track in its row.
    std::function<void(bool)> on_timeline;
    std::function<void(std::size_t)> show_row;
    std::function<GridOverview::Span()> rows_in_sight;
    std::function<void(engine::TrackId)> rename_row;
    // The menu of the track that is selected.
    void show_track_menu() { show_selection_menu(); }
    // Freeze and Bounce in the menus of tracks and clips (UI-164). It must outlive this.
    // `on_bounce` is for a clip in a Slot, or else for what is selected.
    void show_freezing(FreezeModel& freezing) { freezing_ = &freezing; }
    std::function<void(std::optional<engine::ClipId>)> on_bounce;
    void fold(engine::TrackId group) { toggle_fold(group); }

    // Where *Still sounding* in Perform looks (UI-105).
    void list_sounding(PerformModel& model) { next_.list_sounding(model); }
    void list_places(PlacesModel& model) { next_.list_places(model); }

    // The crossfader and the cue output's controls, under what comes next (UI-160). The
    // models must outlive the view.
    void add_crossfader(MixerModel& mixer, ModulationModel& modulation);
    void show_crossfader(bool shown);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;

    // Which view the switch between Grid and Timeline shows at a place of the screen: true for
    // the Timeline, and none away from it.
    [[nodiscard]] std::optional<bool> switch_at(juce::Point<int> screen) const;
    // Clips dragged from here to the Timeline (TED-19), and those from there. The window
    // brings the two together.
    CarryClips on_carry;
    void carry(Carry what, juce::Point<int> screen, const CopiedClips& clips);

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragMove(const juce::StringArray& files, int x, int y) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    // What is there on the screen, for what is dragged from the browser (BRW-6); none for
    // elsewhere.
    [[nodiscard]] std::optional<BrowserModel::Place> place_at(juce::Point<int> screen) const;

    // The actions for what is selected, for the Edit menu and the right-click
    // menus, plus Add.
    void populate_menu(juce::PopupMenu& menu);
    void add_items_of_several(juce::PopupMenu& menu);
    // The shortcuts' actions, on the selection (UI-20).
    void delete_selected();
    void duplicate_selected();
    // Shows what was just pasted, or why nothing was.
    void pasted(const std::string& message);
    void group_selected();
    void clear_sound_of_selected();
    void ungroup_selected();
    void launch_selected();
    // The same with a key, which goes down and up (GRID-30).
    void press_launch_selected();
    // Record Scene (GRID-75), and into the next empty Slot (GRID-77).
    void record_selected_scene();
    void record_below();
    // Shows what the model has to remark, if anything.
    void tell_remark();
    void release_launch();
    // Selects and shows a track, unfolding the Groups it is in, or Main; a Scene; a clip.
    void go_to(engine::TrackId track);
    void go_to(engine::SceneId scene);
    void go_to(engine::TrackId track, engine::ClipId clip);
    // Launching a Scene may have selected the next (GRID-43).
    void reveal_selected_scene();
    void focusLost(FocusChangeType cause) override;
    // The arrows go from Slot to Slot, to the Scenes left of them and the tracks over them;
    // with Shift along the tracks they select those between, and with Alt they move what is
    // selected. Shift+F10 opens its menu (UI-64).
    bool keyPressed(const juce::KeyPress& key) override;
    [[nodiscard]] std::optional<juce::Rectangle<int>> focus_within() const override;
    [[nodiscard]] juce::String told() const;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;
    // Says something in the status bar (empty clears it).
    void show_message(const std::string& message);
    void selected_back_to_timeline();
    std::function<void(const std::string&)> on_message;
    // While controllers are mapped, a click on a Slot or a Scene, or launching what is selected,
    // picks it for a pad (MAP-3), and each shows its pad (UI-158). The model must outlive the view.
    void map_with(ControllerMapModel& controllers) { controllers_ = &controllers; }
    // Whether a track's level is over, for the strip of all tracks. The window sets it.
    std::function<bool(std::size_t)> is_over;

    // The actions for media that is missing (AUD-50): more items for the Add
    // and right-click menus, and asking for the file for a clip's missing file.
    // The window sets them; without them the Grid shows an offline clip but
    // offers no way to link it.
    std::function<void(juce::PopupMenu&)> add_media_items;
    std::function<void(const std::filesystem::path&)> link_file;

private:
    class FoldButton;
    class TrackStop;
    class Header;
    class Body;
    class Scenes;
    friend class Header;
    void go_by(juce::Point<int> way, bool extend);
    void move_by(juce::Point<int> way);
    // The painted part that is selected, in this view's coordinates.
    [[nodiscard]] std::optional<PaintedPart> selected_part() const;
    friend class Body;
    friend class Scenes;

    struct Cell {
        std::size_t track = 0; // its position, not its column: see columns()
        std::size_t scene = 0;
    };

    // What is being dragged, by id.
    struct Drag {
        enum class Kind {
            none,
            clip,
            track,
            scene,
            from_timeline, // clips from there
        };
        Kind kind = Kind::none;
        bool active = false; // moved far enough to be a drag
        engine::TrackId track{};
        engine::SceneId scene{};
        juce::Point<int> pointer; // in this view's coordinates
        bool copy = false;
        CopiedClips clips{}; // for the Timeline, or from it
        bool away = false;   // over the Timeline

        [[nodiscard]] static Drag started(Kind kind, engine::TrackId track, engine::SceneId scene)
        {
            Drag drag;
            drag.kind = kind;
            drag.track = track;
            drag.scene = scene;
            return drag;
        }
    };

    // What the rename editor is for, by id.
    struct RenameTarget {
        enum class Kind { none, track, scene, clip };
        Kind kind = Kind::none;
        engine::TrackId track{};
        engine::SceneId scene{};
    };

    void timerCallback() override;
    void scrollBarMoved(juce::ScrollBar* bar, double new_start) override;
    void scroll_moved() override;

    // Structure and layout.
    void sync_structure();
    [[nodiscard]] std::unique_ptr<FoldButton> take_fold_button(engine::TrackId group);
    void toggle_fold(engine::TrackId group);
    void name_buttons();
    void update_layout();
    void show_overview();
    void leave_timeline(); // for what only the Grid shows
    void go_to(std::size_t track);
    void centre(std::size_t track);
    void apply_scroll();
    [[nodiscard]] bool large() const { return layout_ == WindowLayout::perform; }
    [[nodiscard]] int view_width() const;
    [[nodiscard]] int scroll_x() const { return shared_.x(); }
    void reveal_track(std::size_t track);
    void reveal_scene(std::size_t scene);
    void edited(); // after any edit made here
    void drag_scroll();
    [[nodiscard]] juce::Point<int> body_point(juce::Point<int> point) const;

    // How many columns and rows there are to paint and to click on. An edit made
    // elsewhere, such as an undo, reaches the layout with the next refresh; until
    // then the view may have room for tracks and Scenes that have just gone.
    //
    // A folded Group's tracks have no column (GRP-5), so a track's column is
    // not its position: these are the columns' tracks, by position.
    [[nodiscard]] std::vector<std::size_t> columns() const;
    // The Returns, which stand apart from them.
    [[nodiscard]] std::vector<std::size_t> returns() const;
    [[nodiscard]] std::optional<std::size_t> column_of(std::size_t track) const;
    [[nodiscard]] std::size_t scenes_shown() const;

    // Hit testing, in the content's own coordinates.
    [[nodiscard]] juce::Rectangle<int> slot_bounds(std::size_t column, std::size_t scene) const;
    [[nodiscard]] std::optional<juce::Rectangle<int>> bounds_of(Cell cell) const;
    // Where the mouse is among the columns and the Returns, as a track's position; in this
    // view's coordinates.
    [[nodiscard]] std::optional<grid_layout::ColumnPoint> track_point(juce::Point<int> point) const;
    [[nodiscard]] std::optional<Cell> cell_at(juce::Point<int> point) const;
    [[nodiscard]] std::optional<std::size_t> track_at(int x) const;
    [[nodiscard]] std::optional<std::size_t> scene_at(int y) const;
    [[nodiscard]] static juce::Colour colour_of(const engine::Colour& colour);

    // Editing.
    void show_selection_menu();
    void add_freezing(juce::PopupMenu& menu);
    FreezeModel* freezing_ = nullptr;
    void add_menu_items(juce::PopupMenu& menu);
    void add_track_items(juce::PopupMenu& menu);
    void add_scene();
    void begin_rename(RenameTarget target);
    void finish_rename(bool apply);
    [[nodiscard]] std::optional<juce::Rectangle<int>> rename_bounds() const;
    void import(Cell cell, const juce::File& file);
    void choose_file(Cell cell);
    void make_midi_clip(Cell cell);
    // Whether what is dragged is a `kind`, and the pointer has left where it was pressed.
    [[nodiscard]] bool goes_far_enough(Drag::Kind kind, const juce::MouseEvent& event) const;
    void end_drag();
    void finish_drag(juce::Point<int> point);

    GridModel& model_;
    SharedScroll& shared_;
    int scroll_y_ = 0;
    std::vector<engine::TrackId> tracks_; // those with a column
    std::vector<engine::SceneId> scenes_;
    std::size_t returns_ = 0; // how many
    WindowLayout layout_ = WindowLayout::build;
    bool timeline_ = false; // shown
    grid_layout::GridSizes sizes_ = grid_layout::build_sizes;
    grid_layout::GridPlan plan_;
    grid_layout::TrackColumns columns_;

    // What the timer saw last, to paint again only what has changed: a window at rest is
    // to leave the computer alone.
    void repaint_changed();
    struct SeenSlot {
        juce::Rectangle<int> bounds;
        bool group = false;
        GridModel::SlotView slot;
        bool selected = false;
        bool mappable = false; // now
        std::optional<int> pad{};
        friend bool operator==(const SeenSlot&, const SeenSlot&) = default;
    };
    [[nodiscard]] std::vector<SeenSlot> visible_slots() const;
    std::vector<SeenSlot> seen_slots_;
    [[nodiscard]] bool maps() const { return controllers_ != nullptr && controllers_->on(); }
    bool pick_selected();
    ControllerMapModel* controllers_ = nullptr;
    int ticks_ = 0;

    juce::Component header_clip_;
    juce::Component body_clip_;
    juce::Component scene_clip_;
    GridOverview overview_;
    std::unique_ptr<Header> header_;
    std::unique_ptr<Header> pinned_;
    std::unique_ptr<Body> body_;
    std::unique_ptr<Scenes> scenes_view_;
    NextPanel next_;
    std::unique_ptr<CrossfadePanel> crossfader_;
    juce::TextButton grid_shown_{"Grid"};
    juce::TextButton timeline_shown_{"Timeline"};
    BackButton all_back_{"All back to Timeline"};
    juce::TextButton add_{"+ Track"};
    juce::TextButton add_scene_{"+"};
    juce::ScrollBar returns_bar_{false};
    juce::ScrollBar vbar_{true};
    // One per column, one per track that has clips, and one per Group's column.
    std::vector<std::pair<engine::TrackId, std::unique_ptr<TrackStop>>> stop_buttons_;
    std::vector<std::pair<engine::TrackId, std::unique_ptr<BackButton>>> back_buttons_;
    std::vector<std::pair<engine::TrackId, std::unique_ptr<FoldButton>>> fold_buttons_;

    Drag drag_;
    RenameTarget rename_;
    std::unique_ptr<juce::TextEditor> editor_;
    std::unique_ptr<juce::FileChooser> chooser_;
};

} // namespace evenflow::app
