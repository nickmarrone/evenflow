// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "carrying.hpp"
#include "choice_box.hpp"
#include "lane_rows.hpp"
#include "take_rows.hpp"
#include "place_flags.hpp"
#include "tempo_rows.hpp"
#include "level_controls.hpp"
#include "part_keys.hpp"
#include "value_slider.hpp"

#include <evenflow/app/browser_model.hpp>
#include <evenflow/app/freeze_model.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/lanes_model.hpp>
#include <evenflow/app/input_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/timeline_editor.hpp>
#include <evenflow/app/timeline_layout.hpp>
#include <evenflow/app/timeline_model.hpp>
#include <evenflow/app/takes_model.hpp>
#include <evenflow/app/tempo_model.hpp>
#include <evenflow/app/timeline_views.hpp>
#include <evenflow/app/window_frame.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace evenflow::app {

// The Timeline (UI-120 to UI-125): tracks as rows, with their name, level, Mute and Solo at
// the left and their clips along the time. Over the rows are the loop range and the ruler, and
// over those, if they are shown, the changes of tempo and time signature (TempoRows).
// It lies over the part of the Grid and its strips that has the tracks; Returns, Main and the
// panel of the next change stay beside it.
//
// By mouse:
//   - A click on the ruler goes there (TR-15). The loop range is dragged by its middle and
//     its ends (TR-18). Both keep to the lines of the ruler, but not with Alt held.
//   - A click on a head or in a row selects the track. A right-click has what the Grid has
//     for a track, and a double-click on its name renames it.
//   - A clip is taken by its upper part: dragged it moves, by an edge it is trimmed, and with
//     Shift held what it plays slides under its edges. Ctrl moves a copy, Alt does not snap,
//     and Esc leaves all as it was. A click selects it, with Ctrl or Shift more of them.
//   - A double-click on an empty place of a MIDI Track makes a clip there. Files are dropped
//     onto a row, and clips dragged over the switch above go to the Grid.
//   - From an empty place in the upper part of a row a rectangle selects clips; the lower part
//     of a row selects time, on clips too.
//   - The bent line in a head opens the Lanes of the track under its row (LaneRows). Those of
//     Main and the Returns stay at the bottom, while the rows scroll.
//   - The three lines in a head open the takes of the track, over its Lanes (TakeRows).
//   - The lower edge of a head is dragged to make the row higher or lower.
//   - The wheel goes up and down, with Shift along the time, and with Ctrl it zooms around
//     the pointer.
//
// By keys: on the ruler left and right go a bar back and forward, and with Shift a beat;
// down goes on to the loop range and its ends, which left and right move.
//
// On the clips the arrows go from one to the next, and Return selects. The arrows then move
// what is selected, by steps and tracks; with Shift they move its end, with Alt and Shift its
// start, and with Alt what it plays. Esc lets go of it. While nothing is, Shift with an arrow
// selects time, from the position on, and Return makes a clip of it on a MIDI Track.
//
// The models must outlive the view.
class TimelineView final : public juce::Component,
                           public juce::FileDragAndDropTarget,
                           private juce::Timer,
                           private juce::ScrollBar::Listener {
public:
    TimelineView(TimelineModel& model, TimelineEditor& edits, GridModel& grid, MixerModel& mixer,
                 InputModel& inputs, RecordModel& recorder, ModulationModel& modulation, LanesModel& lanes, TakesModel& takes, TempoModel& tempo, PlacesModel& places,
                 std::function<std::vector<engine::CvOutput>()> cv_outputs);
    ~TimelineView() override;

    TimelineView(const TimelineView&) = delete;
    TimelineView& operator=(const TimelineView&) = delete;
    TimelineView(TimelineView&&) = delete;
    TimelineView& operator=(TimelineView&&) = delete;

    void show_layout(WindowLayout layout);

    // How the user looks at it, and what is called when that changes. The window sets both.
    [[nodiscard]] const TimelineLook& look() const { return look_; }
    void set_look(const TimelineLook& look);
    std::function<void()> on_look_changed;

    // The whole Timeline at once (UI-125).
    void show_all();
    void show_selection();
    void zoom(double factor);
    // Brings the place into sight and selects its flag.
    void go_to_place(engine::PlaceId place);
    // Shows the open lanes of the selected tracks, or hides them (AUT-11).
    void switch_lanes();
    // The same for their takes.
    void switch_takes();
    // Brings the row of the track into sight.
    void reveal(std::size_t track);
    // Selects the clip, brings its start into sight and the keys to it.
    void go_to(engine::ClipId clip);
    // Opens the take rows of its track and selects it there (UI-155).
    void go_to_take(engine::TrackId track, engine::ClipId take, engine::Tick position);
    // The same for an open Lane, which the keys go to.
    void reveal_lane(const engine::ModulationDestination& destination);
    // The positions of the tracks whose rows are in sight, the first and the last.
    [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> in_sight() const;
    void rename(engine::TrackId track);
    // Clips dragged from here to the Grid (TED-19), and those from there. The window brings
    // the two together.
    CarryClips on_carry;
    void carry(Carry what, juce::Point<int> screen, const CopiedClips& clips, bool free);

    // Files make clips where they are dropped (TED-18).
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragMove(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    // The row and the time there on the screen, also over the heads (BRW-6); none for elsewhere.
    [[nodiscard]] std::optional<BrowserModel::Place> place_at(juce::Point<int> screen) const;
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    // Whether the keys are on the clips, rather than on the heads or anything else.
    [[nodiscard]] bool on_clips() const;
    // The same for the takes.
    [[nodiscard]] bool on_takes() const;
    std::function<void()> on_copy; // what is selected

    // Why a click did nothing, or nothing when it did; and a right-click on a track, which is
    // selected by then. The window sets them.
    std::function<void(const std::string&)> on_message;
    std::function<void()> on_track_menu;
    std::function<void()> on_clip_menu; // on a clip, which is selected then
    // It must outlive this.
    void show_freezing(const FreezeModel& freezing) { freezing_ = &freezing; }
    std::function<void(engine::TrackId)> on_fold;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;

private:
    class Ruler;
    class Heads;
    class Clips;
    class PositionLine;
    struct Row {
        engine::TrackId track{};
        std::size_t position = 0; // of the track in the Project
        juce::String name;
        engine::Colour colour{};
        bool selected = false;
        bool group = false;
        bool folded = false;
        std::size_t depth = 0; // how many Groups it is in
        std::vector<std::size_t> holds{}; // a Group's tracks
        friend bool operator==(const Row&, const Row&) = default;
    };

    void timerCallback() override;
    void scrollBarMoved(juce::ScrollBar* bar, double new_start) override;
    void sync_rows();
    void show_state();
    void follow();
    void set_sight(const timeline_layout::Sight& sight, bool by_hand);
    void set_scroll(int y);
    void time_moved();
    void place_rows();
    void place_lanes();
    void set_pinned_scroll(int y);
    [[nodiscard]] LaneRows::Surroundings lane_surroundings();
    [[nodiscard]] TakeRows::Surroundings take_surroundings();
    void place_line();
    void place_time_bar();
    void set_taller(std::optional<engine::TrackId> track, int taller);
    void finish_rename(bool apply);
    void select(engine::TrackId track, juce::ModifierKeys with);
    [[nodiscard]] bool large() const { return sizes_ == timeline_layout::perform_sizes; }
    [[nodiscard]] double time_width() const;
    // Where the loop range begins, under the rows of the tempo if they are shown.
    [[nodiscard]] int ruler_y() const;
    [[nodiscard]] std::vector<timeline_layout::Mark> marks() const;
    [[nodiscard]] engine::Tick snapped(engine::Tick tick) const;
    [[nodiscard]] engine::Tick tick_at_x(int x) const;
    void say(const std::string& refused) const;
    [[nodiscard]] engine::Tick last_tick() const;
    void look_changed() const;

    TimelineModel& model_;
    TimelineEditor& edits_;
    const FreezeModel* freezing_ = nullptr;
    GridModel& grid_;
    MixerModel& mixer_;
    InputModel& inputs_;
    RecordModel& recorder_;
    ModulationModel& modulation_;
    LanesModel& lanes_model_;
    TakesModel& takes_model_;
    PlacesModel& places_model_;
    std::function<std::vector<engine::CvOutput>()> cv_outputs_;
    TimelineLook look_;
    timeline_layout::Sizes sizes_ = timeline_layout::build_sizes;
    std::vector<Row> rows_;
    timeline_layout::Rows heights_;
    int scroll_y_ = 0;
    int pinned_y_ = 0; // so far are the Lanes without a row scrolled
    TimelineModel::Now now_;
    bool waits_ = false; // Follow does, for the user looks elsewhere
    double moved_by_hand_ = 0.0; // when the view last was, in ms
    std::uint64_t selections_ = 0;
    std::tuple<engine::LoopRange, bool, bool> seen_loop_{}; // on, and with Punch

    std::unique_ptr<Ruler> ruler_;
    juce::Component heads_clip_;
    std::unique_ptr<Heads> heads_;
    std::unique_ptr<Clips> clips_;
    juce::Component pinned_heads_clip_; // the Lanes of Main and the Returns, at the bottom
    juce::Component pinned_heads_;
    juce::Component pinned_curves_clip_;
    juce::Component pinned_curves_;
    juce::TextButton draw_{"Draw"};
    juce::TextButton use_{"Use"};
    std::unique_ptr<TakeRows> takes_; // in the same as the Lanes, over them
    std::unique_ptr<LaneRows> lanes_; // in the components before
    std::unique_ptr<PositionLine> line_;
    std::unique_ptr<TempoRows> tempo_rows_;
    std::unique_ptr<PlaceFlags> places_;
    juce::TextButton tempo_{"Tempo"};
    juce::TextButton loop_{"Loop"};
    juce::TextButton follow_{"Follow"};
    juce::TextButton all_{"Show all"};
    ChoiceBox counts_;
    ValueSlider row_height_;
    ChoiceBox step_;
    juce::ScrollBar time_bar_{false};
    juce::ScrollBar rows_bar_{true};
    juce::ScrollBar pinned_bar_{true};
    std::unique_ptr<juce::TextEditor> editor_;
    engine::TrackId renaming_{};
};

} // namespace evenflow::app
