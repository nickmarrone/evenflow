// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/grooves_model.hpp>
#include <evenflow/app/clip_region.hpp>
#include <evenflow/app/control_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/project.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace evenflow::app {

// The files the audio file chooser lists: every format Evenflow imports
// (AUD-1), as wildcards between semicolons, in both cases because some
// systems' choosers tell them apart.
[[nodiscard]] std::string audio_file_patterns();

// "Smooth", for a Stretch mode as it is shown.
[[nodiscard]] std::string stretch_mode_name(engine::StretchMode mode);

// The time signatures offered for a clip (AUD-47), in menu order.
[[nodiscard]] const std::vector<engine::TimeSignature>& time_signature_choices();
// "4/4".
[[nodiscard]] std::string time_signature_name(const engine::TimeSignature& signature);

// What the detail area shows of the selected clip and the edits it makes
// (UI-4, AUD-40 to AUD-48, MID-10), without widgets.
//
// Every edit goes to the Project, which then has unsaved changes, and to the
// engine, so it is heard from the next block (AUD-48). Each is a step of the
// undo history (PRJ-30); the gain changes of one drag are one. Each returns
// an empty string, or a message for the user saying why it was refused or
// what it came to instead; none throws.
//
// A text field or a menu can stay open while the selection moves, the clip is
// moved or deleted, or another Project is opened. It keeps a Target, the
// clip's id and the Project's generation, and the edit finds the clip by them
// when it is made, doing nothing, and saying so, if it is gone.
//
// With several clips selected (UI-173) the settings that they can share go to all of them: not
// the name, positions, Anchors, Transients and notes, which are the one clip's that is shown.
//
// A clip whose media is missing (AUD-50) keeps every setting. Its name,
// colour, gain, launch quantization, time signature, declick, Active switch
// and pitch settings can be edited; what needs the file (its region, loop,
// Stretch and Anchors) is refused with a message saying to link the file first.
//
// Positions are musical in a stretched audio clip or a MIDI clip and in
// seconds into the file in an unstretched one (AUD-11). An audio clip keeps
// the one it is not using, so switching Stretch back brings it back.
//
// UI thread only. The session must outlive it.
class ClipModel {
public:
    ClipModel(ProjectSession& session, GroovesModel& grooves);

    // A clip, by identity, in the Project that was open when it was made.
    struct Target {
        std::uint64_t project = 0;
        engine::ClipId clip{};
        friend bool operator==(const Target&, const Target&) noexcept = default;
    };

    // The positions the user can type.
    enum class Field { start, end, loop_start, loop_length };

    // Where a position is on the waveform: 0 at the file's start, 1 at its end
    // (a stretched clip's region may reach past it).
    struct Markers {
        double start = 0.0;
        double end = 1.0;
        double loop_start = 0.0;
        double loop_end = 1.0;
        friend bool operator==(const Markers&, const Markers&) noexcept = default;
    };

    // A clip, or the part between two places on its waveform, from 0 to 1.
    struct Part {
        double from = 0.0;
        double to = 1.0;
    };

    struct View {
        // False when no clip is selected.
        bool shown = false;
        Target target;
        std::size_t selected = 1; // with the others that are selected (UI-173)
        bool midi = false;
        std::string name;
        std::optional<engine::Colour> colour; // the clip's own
        std::optional<engine::Colour> seen_colour; // that, or its track's
        bool active = true;
        engine::LaunchMode launch_mode = engine::LaunchMode::trigger;
        bool legato = false;
        double velocity_to_volume = 0.0;
        engine::NextAction next_action;
        // Its bars: the clip's, or else the Project's.
        engine::TimeSignature signature;
        std::optional<engine::LaunchQuantization> launch_quantization; // the clip's own
        std::optional<engine::TimeSignature> time_signature;           // the clip's own

        // The positions as the fields show them.
        std::string start;
        std::string end;
        std::string loop_start;
        std::string loop_length;
        bool loop = false;
        bool can_loop = true; // an unstretched clip cannot (AUD-12)

        // Audio clips only.
        double gain_db = 0.0;
        bool declick = true;
        bool reversed = false; // it plays backwards (TED-10)
        bool stretch = false;
        engine::StretchMode stretch_mode = engine::StretchMode::repitch;
        engine::SliceSettings slices; // for when the mode is Slices (AUD-62, AUD-63)
        // What moves its slices (GRV-6), and its name; only in Slices.
        std::optional<engine::GrooveUse> groove;
        std::string groove_name;
        // In Slices, where they are cut: the positions on the waveform at which each begins,
        // and the end of the last.
        std::vector<double> cuts;
        // Pitch (AUD-43): semitones and cents, whether the formants are kept,
        // and whether the clip can be transposed at all: only a stretched clip
        // in Smooth or Slices can (AUD-30, AUD-65).
        int transpose = 0;
        double detune_cents = 0.0;
        bool preserve_formants = false;
        bool can_transpose = false;
        std::shared_ptr<const engine::WaveformOverview> overview;
        Markers markers;

        // A stretched clip's Anchors (AUD-22), in order, and the tempo they
        // imply, as "120.00" (AUD-23). Empty and blank for any other clip.
        struct Anchor {
            engine::Tick tick = 0;
            std::size_t sample = 0;
            double position = 0.0; // of the file's waveform, 0 to 1
            std::string text;      // where it lands, as "3.2"
            friend bool operator==(const Anchor&, const Anchor&) noexcept = default;
        };
        std::vector<Anchor> anchors;
        std::string source_tempo;
        // How that was found, in words, and whether it is sure (AUD-54); empty if that is not
        // known, and without a tempo.
        std::string tempo_from;
        // Its transients that count (AUD-51), in order, and how weak one may be to (AUD-53).
        struct Transient {
            std::size_t frame = 0;
            double position = 0.0; // of the file's waveform, 0 to 1
            friend bool operator==(const Transient&, const Transient&) noexcept = default;
        };
        std::vector<Transient> transients;
        double transient_sensitivity = 0.5;
        // The file's length in frames; 0 without audio.
        std::size_t frames = 0;
        // Where in the file it plays now, 0 to 1, if it does.
        std::optional<double> playing;

        // The clip's media is missing or unusable and the clip plays silence
        // (AUD-50, UI-22): `file` is the file as the clip names it, and
        // `offline_reason` says in words what is wrong with it. The positions
        // above are blank and the waveform is empty: they would need the file.
        bool offline = false;
        std::string file;
        std::string offline_reason;

        // Of a clip on the Timeline, in place of what is for launching (UI-129).
        struct OnTimeline {
            std::string position;
            std::string length;
            // Audio clips only (TED-11): how long, "0" for none, and the curves from -1 to +1.
            std::string fade_in;
            std::string fade_out;
            double curve_in = 0.0;
            double curve_out = 0.0;
            // Into the next clip (TED-13), if there is one that it touches.
            bool can_crossfade = false;
            std::string crossfade; // "0" for none
            std::optional<engine::Crossfade::Shape> shape; // of one that there is
        };
        std::optional<OnTimeline> on_timeline;
    };

    // The selected clip, of the Grid or of the Timeline.
    [[nodiscard]] View view() const;

    // Puts what was typed in a field. Text that is not a position changes
    // nothing.
    std::string set_position(const Target& target, Field field, const std::string& text);
    std::string set_loop(const Target& target, bool loop);

    // Clips on the Timeline only. A length goes as far as there is something to play and room;
    // the fades of a clip are together at most as long as it (TED-11). What is held to less
    // than was typed says so.
    enum class Edge { start, end };
    std::string set_place(const Target& target, const std::string& text);
    std::string set_length(const Target& target, const std::string& text);
    std::string set_fade(const Target& target, Edge edge, const std::string& text);
    // `text` in percent, from -100 to +100.
    std::string set_fade_curve(const Target& target, Edge edge, const std::string& text);
    // Into the clip that this one touches with its end (TED-13); 0 takes it away.
    std::string set_crossfade(const Target& target, const std::string& text);
    std::string set_crossfade_shape(const Target& target, engine::Crossfade::Shape shape);
    [[nodiscard]] static std::string curve_text(double curve); // "-35 %"
    // Sets start and end of an audio clip to two places on its waveform, from 0 to 1 (TED-8).
    std::string crop(const Target& target, double from, double to);
    // The start, the end and the loop as they are, in ticks, or in frames for an audio clip that
    // is not stretched. A drag of one of them starts from there and is one undo step (UI-172).
    [[nodiscard]] std::optional<clip_region::Region> region(const Target& target) const;
    std::string drag_edge(const Target& target, const clip_region::Region& from,
                          clip_region::Edge edge, std::int64_t to, std::int64_t least,
                          Gesture gesture);
    // In the same units: a place on the waveform, and the step that an edge snaps to there, a
    // beat or what the ruler has between them; 0 for a clip without beats.
    [[nodiscard]] std::int64_t place_at(const Target& target, double position) const;
    [[nodiscard]] std::int64_t snap_step(const Target& target, double width) const;
    // The beat nearest to such a place, for a clip that has beats; or a line between beats, if
    // the whole waveform is so wide that the ruler has some.
    [[nodiscard]] double beat_near(const Target& target, double position, double width = 1.0) const;

    // A clip is always called something: an empty name changes nothing.
    std::string set_name(const Target& target, const std::string& name);
    // Empty: the track's colour.
    std::string set_colour(const Target& target, std::optional<engine::Colour> colour);
    std::string set_active(const Target& target, bool active);
    std::string set_launch_mode(const Target& target, engine::LaunchMode mode);
    std::string set_legato(const Target& target, bool legato);
    // As typed, from 0 to 100 % (GRID-81).
    std::string set_velocity_to_volume(const Target& target, const std::string& percent);
    std::string set_next_action(const Target& target, const engine::NextAction& action,
                                Gesture gesture = {});
    // Empty: the Project's, Global.
    std::string set_launch_quantization(const Target& target,
                                        std::optional<engine::LaunchQuantization> quantization);
    // Empty: the Project's.
    std::string set_time_signature(const Target& target,
                                   std::optional<engine::TimeSignature> signature);

    // Audio clips only.
    std::string set_declick(const Target& target, bool declick);
    std::string set_reversed(const Target& target, bool reversed);
    std::string set_stretch(const Target& target, bool stretch);
    std::string set_stretch_mode(const Target& target, engine::StretchMode mode);
    // How a clip is cut, and how its slices play; the length is a share from 0.01 to 1.
    std::string set_cut_at(const Target& target, engine::CutAt cut);
    std::string set_slice_length(const Target& target, const std::string& percent);
    std::string set_slice_fill(const Target& target, bool fill);
    // Gain, as its slider moves. The Project has it at once; the engine is
    // given it at most every gain_interval, because each change compiles the
    // Project.
    std::string set_gain_db(const Target& target, double gain_db, Gesture gesture = {});
    static constexpr std::chrono::milliseconds gain_interval{50};
    // Transpose by `semitones` and detune by `cents` (AUD-43), from -48 to 48
    // and -50 to 50 (what is beyond is the limit). Only a stretched clip in
    // Smooth or Slices sounds transposed or detuned; any other is refused, saying
    // so. A drag, made with a gesture, is one undo step; the engine is handed
    // it once the drag has been still for pitch_interval, because
    // each new pitch makes stretchers for it, which takes a moment.
    std::string set_transpose(const Target& target, int semitones, Gesture gesture = {});
    std::string set_detune_cents(const Target& target, double cents, Gesture gesture = {});
    // Keeps a transposed voice's timbre where it was (AUD-30).
    std::string set_preserve_formants(const Target& target, bool preserve);
    static constexpr std::chrono::milliseconds pitch_interval{250};

    // Anchors of a stretched audio clip (AUD-22 to AUD-25). `tick` is a
    // position in the clip, `index` an Anchor's place in View::anchors, and
    // `sample` a frame of the file. Each is one undo step; a move or a slide
    // made with a gesture, as a drag makes them, is one step for the whole
    // drag, and reaches the engine at most every gain_interval.
    //
    // The tick at which the audio `position` of the way through the file (0
    // to 1, as View::Anchor::position) plays, for a view that turns a point
    // on the waveform into a position; nothing for a clip that is not
    // stretched or is gone.
    [[nodiscard]] std::optional<engine::Tick> tick_at(const Target& target, double position) const;
    // That position in words: bar, beat and sixteenth, as the transport shows one, "2.3.1".
    [[nodiscard]] std::string position_text(const Target& target, engine::Tick tick) const;
    // The ruler over a waveform `width` pixels wide (UI-85): its bars, and beats where there
    // is room; for a clip that is not stretched, seconds. Nothing for one without audio.
    struct RulerMark {
        double position = 0.0; // of the waveform, 0 to 1
        bool major = false;    // a bar, or a second
        std::string label;
        friend bool operator==(const RulerMark&, const RulerMark&) = default;
    };
    // `width` is that of the whole file; with a part of it only its marks, and finer ones where
    // they have room.
    [[nodiscard]] std::vector<RulerMark> ruler(const Target& target, double width,
                                               const std::optional<Part>& part = {}) const;
    // Adds an Anchor at `tick` that pins the audio playing there, so nothing
    // is heard to change.
    std::string add_anchor(const Target& target, engine::Tick tick);
    // What a Next Action can do.
    [[nodiscard]] std::vector<GridModel::NextChoiceItem> next_choices() const;
    // Plays an audio clip from this place in its waveform (0 to 1), on the next boundary of the
    // global launch quantization (GRID-51).
    std::string play_from(const Target& target, double position);
    // Moves an Anchor to another musical position, keeping its audio. It
    // stops short of its neighbours. Moving the last Anchor re-times the clip.
    std::string move_anchor(const Target& target, std::size_t index, engine::Tick tick,
                            Gesture gesture = {});
    // Slides the audio under an Anchor: it pins another sample and stays at
    // its position. It stops short of its neighbours and the file's ends.
    std::string slide_anchor(const Target& target, std::size_t index, std::size_t sample,
                             Gesture gesture = {});
    // The transients of an audio clip (AUD-53). `index` is one's place in View::transients. One
    // that is moved stops short of its neighbours; a drag of it is one undo step.
    std::string set_transient_sensitivity(const Target& target, double sensitivity,
                                          Gesture gesture = {});
    std::string add_transient(const Target& target, double position);
    std::string move_transient(const Target& target, std::size_t index, double position,
                               Gesture gesture = {});
    std::string delete_transient(const Target& target, std::size_t index);
    // Sets an Anchor on each transient there, without changing the sound (AUD-59).
    std::string set_anchors_on_transients(const Target& target, Part part);
    // Moves the transients there towards the grid (AUD-60): by one of quantize_steps(), and a
    // strength from 0 to 1.
    struct QuantizeStep {
        const char* name;
        engine::Tick ticks;
    };
    [[nodiscard]] static std::span<const QuantizeStep> quantize_steps();
    static constexpr std::size_t usual_quantize_step = 4; // 1/16
    std::string quantize(const Target& target, std::size_t step, double strength, Part part);

    // ---- The groove of an audio clip, which has to be in Slices (GRV-6) --------------------

    [[nodiscard]] GroovesModel& grooves() const noexcept { return grooves_; }
    // As the Project has it.
    [[nodiscard]] const engine::Groove* its_groove() const;
    std::string set_groove(const Target& target, const std::optional<engine::Groove>& groove);
    std::string change_groove(const Target& target, const engine::GrooveUse& use,
                              Gesture gesture = {});
    // Anchors where its slices are heard, in place of the groove (GRV-5).
    std::string write_groove(const Target& target);
    // Of any audio clip with transients, against the grid of quantize_steps() (GRV-2).
    std::string take_groove(const Target& target, std::size_t step);

    // The transient near `position`, within `reach` of the waveform, or else `position`.
    [[nodiscard]] double transient_near(const Target& target, double position, double reach) const;
    // A clip keeps at least one Anchor.
    std::string delete_anchor(const Target& target, std::size_t index);
    // Re-stretches the clip to a source tempo, in BPM from 20 to 999: the
    // Anchors' positions, and the region, scale with it. The text may end in
    // "BPM". Halve and double are for a tempo read an octave out.
    std::string set_source_tempo(const Target& target, const std::string& text);
    std::string halve_source_tempo(const Target& target);
    std::string double_source_tempo(const Target& target);
    // Fits it as an import does, with what its transients tell now (AUD-58).
    std::string find_tempo_again(const Target& target);
    // Sets an Anchor on every bar or beat that its transients tell (AUD-57).
    using Follow = engine::Project::Follow;
    std::string follow_beats(const Target& target, Follow follow);
    // Makes `tick` the clip's start: what is before it is no longer part of
    // the clip, and the region moves with the audio (AUD-24).
    std::string set_downbeat(const Target& target, engine::Tick tick);
    // Replaces the Anchors with one at the clip's start and one `bars` bars
    // later, at the file's end (AUD-25).
    std::string fit_to_bars(const Target& target, int bars);

    // The gain slider: from gain_floor_db, which reads "-inf dB" and is
    // silence, to +24 dB (AUD-42).
    static constexpr double gain_floor_db = -60.0;
    [[nodiscard]] static ControlSpec gain_control();
    // The transpose slider, -48 to +48 semitones in whole steps, and the detune
    // slider, -50 to +50 cents (AUD-43).
    [[nodiscard]] static ControlSpec transpose_control();
    [[nodiscard]] static ControlSpec detune_control();
    [[nodiscard]] static ControlSpec sensitivity_control(); // in percent
    [[nodiscard]] static double gain_from_control(double value) noexcept;
    [[nodiscard]] static double control_from_gain(double gain_db) noexcept;

private:
    // Where the clip is now.
    using Place = engine::ClipPlace;
    [[nodiscard]] std::optional<Place> find(const Target& target) const;
    [[nodiscard]] engine::TimeSignature signature_of(const Place& place) const;
    [[nodiscard]] static bool musical(const Place& place);
    [[nodiscard]] clip_region::Region region_of(const Place& place) const;
    [[nodiscard]] View::OnTimeline on_timeline(const Place& place) const;
    // How long a part of a clip of the Timeline is, in what TimelineClip::plays_for() counts.
    [[nodiscard]] std::string span_text(const engine::TimelineClip& clip, std::int64_t span) const;
    [[nodiscard]] std::optional<std::int64_t> span_of(const engine::TimelineClip& clip,
                                                      const std::string& text) const;
    // edit() of a clip that is still on the Timeline.
    template <class Make>
    std::string edit_placed(const Target& target, EditName name, Make&& make);
    // Throws as the Project's setters do.
    void apply(const Place& place, const clip_region::Region& region);

    // ProjectEditor::edit() on the clip, if it is still there; what throws
    // becomes a message.
    template <class Make>
    std::string edit(const Target& target, EditName name, Make&& make, Gesture gesture = {},
                     Delivery delivery = {});
    // The same on all the clips that are selected, if it is one of them: a setting that they can
    // share. What this clip refuses is refused; another that cannot have it is left as it is.
    template <class Make>
    std::string edit_each(const Target& target, EditName name, Make&& make, Gesture gesture = {},
                          Delivery delivery = {});
    // The edit of the groove of a clip in Slices.
    template <class Make>
    std::string edit_groove(const Target& target, EditName name, Make&& make,
                            Gesture gesture = {});
    std::string edit_slices(const Target& target,
                            const std::function<void(engine::SliceSettings&)>& change);
    // The edit of a stretched audio clip's Anchors.
    template <class Make>
    std::string edit_anchors(const Target& target, EditName name, Make&& make,
                             Gesture gesture = {});
    // The edit of an audio clip's transients, which are of its file: `make` is given the clip
    // and them.
    template <class Make>
    std::string edit_transients(const Target& target, EditName name, Make&& make,
                                Gesture gesture = {});
    // Re-stretches to `bpm`, which the edit has checked is a tempo.
    std::string restretch(const Place& place, double bpm);

    ProjectSession& session_;
    GroovesModel& grooves_;
};

} // namespace evenflow::app
