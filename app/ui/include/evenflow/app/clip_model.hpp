// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/clip_region.hpp>
#include <evenflow/app/control_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The files the audio file chooser lists: every format Evenflow imports
// (AUD-1), as wildcards between semicolons, in both cases because some
// systems' choosers tell them apart.
[[nodiscard]] std::string audio_file_patterns();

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
// A clip whose media is missing (AUD-50) keeps every setting. Its name,
// colour, gain, launch quantization, time signature, declick, Active switch
// and pitch settings can be edited; what needs the file (its region, loop,
// Stretch and Anchors) is refused with a message saying to link the file first.
//
// Positions are musical in a stretched audio clip or a MIDI clip and in
// seconds into the file in an unstretched one (AUD-11). An audio clip keeps
// the one it is not using, so switching Stretch back brings it back.
//
// UI thread only. The session and the engine must outlive it.
class ClipModel {
public:
    using Clock = std::function<std::chrono::steady_clock::time_point()>;

    ClipModel(ProjectSession& session, engine::Engine& engine,
              Clock clock = [] { return std::chrono::steady_clock::now(); });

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

    struct View {
        // False when no clip is selected.
        bool shown = false;
        Target target;
        bool midi = false;
        std::string name;
        std::optional<engine::Colour> colour; // the clip's own
        bool active = true;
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
        bool stretch = false;
        engine::StretchMode stretch_mode = engine::StretchMode::repitch;
        // Pitch (AUD-43): semitones and cents, whether the formants are kept,
        // and whether the clip can be transposed at all: only a stretched clip
        // in High quality can (AUD-30).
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
        // The file's length in frames; 0 without audio.
        std::size_t frames = 0;

        // The clip's media is missing or unusable and the clip plays silence
        // (AUD-50, UI-22): `file` is the file as the clip names it, and
        // `offline_reason` says in words what is wrong with it. The positions
        // above are blank and the waveform is empty: they would need the file.
        bool offline = false;
        std::string file;
        std::string offline_reason;
    };

    // The selected clip.
    [[nodiscard]] View view() const;

    // Puts what was typed in a field. Text that is not a position changes
    // nothing.
    std::string set_position(const Target& target, Field field, const std::string& text);
    std::string set_loop(const Target& target, bool loop);

    // A clip is always called something: an empty name changes nothing.
    std::string set_name(const Target& target, const std::string& name);
    // Empty: the track's colour.
    std::string set_colour(const Target& target, std::optional<engine::Colour> colour);
    std::string set_active(const Target& target, bool active);
    // Empty: the Project's, Global.
    std::string set_launch_quantization(const Target& target,
                                        std::optional<engine::LaunchQuantization> quantization);
    // Empty: the Project's.
    std::string set_time_signature(const Target& target,
                                   std::optional<engine::TimeSignature> signature);

    // Audio clips only.
    std::string set_declick(const Target& target, bool declick);
    std::string set_stretch(const Target& target, bool stretch);
    std::string set_stretch_mode(const Target& target, engine::StretchMode mode);
    // Gain, as its slider moves. The Project has it at once; the engine is
    // given it at most every gain_interval, because each change compiles the
    // Project. poll() hands over the last of a drag.
    std::string set_gain_db(const Target& target, double gain_db, Gesture gesture = {});
    static constexpr std::chrono::milliseconds gain_interval{50};
    // Transpose by `semitones` and detune by `cents` (AUD-43), from -48 to 48
    // and -50 to 50 (what is beyond is the limit). Only a stretched clip in
    // High quality sounds transposed or detuned; any other is refused, saying
    // so. A drag, made with a gesture, is one undo step; the engine is handed
    // it, by poll(), once the drag has been still for pitch_interval, because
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
    // Adds an Anchor at `tick` that pins the audio playing there, so nothing
    // is heard to change.
    std::string add_anchor(const Target& target, engine::Tick tick);
    // Moves an Anchor to another musical position, keeping its audio. It
    // stops short of its neighbours. Moving the last Anchor re-times the clip.
    std::string move_anchor(const Target& target, std::size_t index, engine::Tick tick,
                            Gesture gesture = {});
    // Slides the audio under an Anchor: it pins another sample and stays at
    // its position. It stops short of its neighbours and the file's ends.
    std::string slide_anchor(const Target& target, std::size_t index, std::size_t sample,
                             Gesture gesture = {});
    // A clip keeps at least one Anchor.
    std::string delete_anchor(const Target& target, std::size_t index);
    // Re-stretches the clip to a source tempo, in BPM from 20 to 999: the
    // Anchors' positions, and the region, scale with it. The text may end in
    // "BPM". Halve and double are for a tempo read an octave out.
    std::string set_source_tempo(const Target& target, const std::string& text);
    std::string halve_source_tempo(const Target& target);
    std::string double_source_tempo(const Target& target);
    // Makes `tick` the clip's start: what is before it is no longer part of
    // the clip, and the region moves with the audio (AUD-24).
    std::string set_downbeat(const Target& target, engine::Tick tick);
    // Replaces the Anchors with one at the clip's start and one `bars` bars
    // later, at the file's end (AUD-25).
    std::string fit_to_bars(const Target& target, int bars);

    // Call regularly. Hands the engine what set_gain_db() and a drag of an
    // Anchor held back.
    void poll();

    // The gain slider: from gain_floor_db, which reads "-inf dB" and is
    // silence, to +24 dB (AUD-42).
    static constexpr double gain_floor_db = -60.0;
    [[nodiscard]] static ControlSpec gain_control();
    // The transpose slider, -48 to +48 semitones in whole steps, and the detune
    // slider, -50 to +50 cents (AUD-43).
    [[nodiscard]] static ControlSpec transpose_control();
    [[nodiscard]] static ControlSpec detune_control();
    [[nodiscard]] static double gain_from_control(double value) noexcept;
    [[nodiscard]] static double control_from_gain(double gain_db) noexcept;

private:
    // Where the clip is now.
    struct Place {
        engine::TrackId track{};
        std::size_t scene = 0;
        const engine::AudioClip* audio = nullptr; // or:
        const engine::MidiClip* midi = nullptr;
    };
    [[nodiscard]] std::optional<Place> find(const Target& target) const;
    [[nodiscard]] engine::TimeSignature signature_of(const Place& place) const;
    [[nodiscard]] static bool musical(const Place& place);
    [[nodiscard]] clip_region::Region region_of(const Place& place) const;
    // Throws as the Project's setters do.
    void apply(const Place& place, const clip_region::Region& region);

    // Finds the clip, makes the edit and hands it to the engine. `make` returns
    // the message, if any, and may throw what a Project's setters throw.
    // The edit is recorded as an undo step called `name`.
    template <class Make>
    // A drag's edit (`gesture`) is handed over at most every `interval`, or,
    // with `settle`, only once no edit has come for `interval`.
    std::string edit(const Target& target, std::string name, Make&& make, Gesture gesture = {},
                     std::chrono::milliseconds interval = gain_interval, bool settle = false);
    // The edit of a stretched audio clip's Anchors.
    template <class Make>
    std::string edit_anchors(const Target& target, std::string name, Make&& make,
                             Gesture gesture = {});
    // Re-stretches to `bpm`, which the edit has checked is a tempo.
    std::string restretch(const Place& place, double bpm);
    void hand_over();

    ProjectSession& session_;
    engine::Engine& engine_;
    Clock clock_;
    std::optional<std::chrono::steady_clock::time_point> handed_over_;
    bool held_back_ = false;
    std::chrono::milliseconds hold_ = gain_interval; // how long the edit held back waits
    bool settle_ = false;                            // ... for quiet rather than since the last
    std::chrono::steady_clock::time_point last_edit_{};
};

} // namespace evenflow::app
