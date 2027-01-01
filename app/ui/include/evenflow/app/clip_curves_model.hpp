// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/lanes_model.hpp>
#include <evenflow/app/project_session.hpp>

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/controller_curve.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/note_curves.hpp>
#include <evenflow/engine/stretch.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace evenflow::app {

// The curves of the clip that is selected (UI-129): its Clip Automation, in a Slot, and what it
// has for each Clip Modulation Source of its track. One of them shows; which one stays as other
// clips are selected, as far as they can have it. Under the notes of a MIDI clip there are its
// controllers and the velocities to choose from too (UI-150).
//
// UI thread only. What it is given must outlive it.
class ClipCurvesModel {
public:
    using Tick = engine::Tick;
    using Target = ClipModel::Target;
    using Curve = std::variant<engine::ModulationDestination, engine::ModulatorId,
                               engine::MidiController, engine::NoteExpressionKind>;
    enum class Below : std::uint8_t { velocities, chances, note, controller, curve };

    ClipCurvesModel(ProjectSession& session, LanesModel& lanes);

    // Which notes of the clip are selected, as the note editor knows.
    using Selected = std::function<bool(const engine::MidiNote&)>;
    void set_selected_notes(Selected selected) { is_selected_ = std::move(selected); }

    // The curve of a note, over the clip (MPE-4).
    struct NoteLine {
        engine::NoteCurves curves;
        engine::NoteExpressionKind kind = engine::NoteExpressionKind::bend;
        Tick from = 0;
        Tick to = 0;
        bool selected = false;
        friend bool operator==(const NoteLine&, const NoteLine&) = default;
    };

    struct Item {
        Curve curve;
        std::string tag; // of a Source
        std::string name;
        bool drawn = false; // it has points
        friend bool operator==(const Item&, const Item&) = default;
    };
    struct View {
        bool shown = false; // a clip is selected
        Target target;
        bool on_timeline = false;     // where there is no Clip Automation (CLA-5)
        bool can_add_source = false; // the track has room for one more
        // Under notes, which of these shows; the items are those of it.
        std::optional<Below> below;
        std::vector<Item> items;
        std::optional<std::size_t> chosen; // none shows
        // Of the one chosen.
        engine::AutomationPoints points;
        engine::DestinationRange range;
        double level = 0.0;         // where there are no points
        std::optional<Tick> length; // its own, or the clip's (CLA-2)
        // What the clip plays, in the ticks of its curves.
        Tick from = 0;
        Tick to = 0;
        bool seconds = false; // places are in seconds, as the clip is not stretched
        engine::TimeSignature signature;
        // Of a curve that notes have: the one whose points these are, the first of those
        // selected, and the curves of the others.
        std::optional<NoteLine> note{};
        std::vector<NoteLine> others{};
        friend bool operator==(const View&, const View&) = default;
    };
    [[nodiscard]] View view() const;
    // The same with this Source chosen, for its own tab. Nothing is shown if the clip is on
    // another track.
    [[nodiscard]] View view_of(engine::ModulatorId source) const;

    // None shows none, until another is chosen.
    void choose(std::optional<Curve> curve);
    // Under the notes of a MIDI clip: the curve that was chosen there last, if there is one.
    void choose_below(Below below);
    // The parameters that the clip can have Clip Automation for; those that it has are
    // `automated`, and the one that shows is `open`. None for a clip on the Timeline.
    [[nodiscard]] std::vector<LanesModel::Offer> offers() const;
    // Adds a Clip Modulation Source to the clip's track, and chooses it.
    std::string add_source();

    // Edits: why nothing came of it, or nothing. Without points the curve is gone.
    std::string set_points(const Target& target, const Curve& curve,
                           const engine::AutomationPoints& points, const char* name);
    std::string set_length(const Target& target, const Curve& curve, std::optional<Tick> length);

    // How far up and down the lane shows a note's bend, in semitones; further if it goes there.
    static constexpr std::array<int, 4> bend_ranges{2, 12, 24, 96};
    void show_bends(int semitones) { bends_shown_ = semitones; }

    // The lengths of its own that a curve is offered, and what each is called.
    [[nodiscard]] static std::vector<Tick> lengths(const View& view);
    [[nodiscard]] static std::string length_text(const View& view, std::optional<Tick> length);
    // A place in the clip, and back: "2.3.1", or "1.250 s".
    [[nodiscard]] static std::string position_text(const View& view, Tick tick);
    [[nodiscard]] static std::optional<Tick> position_of(const View& view,
                                                         const std::string& text);
    // A value of the curve in words, and back: none if that is no value of it.
    [[nodiscard]] std::string text(const Curve& curve, double value) const;
    [[nodiscard]] std::optional<double> value(const Curve& curve, std::string_view text) const;

    // Where in the waveform of an audio clip a tick of its curves is, from 0 to 1.
    class Waveform {
    public:
        explicit Waveform(const engine::AudioClip& clip);
        [[nodiscard]] double position_of(double tick) const;
        [[nodiscard]] double tick_at(double position) const;

    private:
        std::optional<engine::AnchorMap> map_; // or it is not stretched
        double frames_ = 1.0;
        double ticks_per_frame_ = 1.0;
    };
    // None for a MIDI clip, or without the file.
    [[nodiscard]] std::optional<Waveform> waveform(const Target& target) const;

private:
    // With `own_tab`, a Source shows whatever is chosen under the notes.
    [[nodiscard]] View view_with(const std::optional<Curve>& wanted, bool own_tab = false) const;
    [[nodiscard]] std::optional<engine::ClipPlace> selected() const;

    ProjectSession& session_;
    LanesModel& lanes_;
    [[nodiscard]] Below below(const engine::MidiClip& clip) const;
    // How far the pitch and gate device of the clip's track bends, in semitones.
    [[nodiscard]] std::optional<double> bend_range() const;

    std::optional<Curve> chosen_; // not a controller
    std::uint64_t chosen_in_ = 0; // the Project that it is of
    bool none_ = false;
    std::optional<Below> below_;
    engine::MidiController controller_{};
    engine::NoteExpressionKind expression_ = engine::NoteExpressionKind::bend;
    int bends_shown_ = 12;
    Selected is_selected_;
    void fill_notes(View& view, const engine::MidiClip& clip) const;
    std::string set_note_points(const engine::ClipPlace& place, engine::NoteExpressionKind kind,
                                const engine::AutomationPoints& points, const char* name);
};

} // namespace evenflow::app
