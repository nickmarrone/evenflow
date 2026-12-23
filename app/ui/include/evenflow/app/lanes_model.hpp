// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/timeline_views.hpp>
#include <evenflow/app/project_session.hpp>

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulation.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

// The Lanes of the Timeline (UI-126): which are open, what each shows, and the edits of its
// points. Which are open goes with the Project that is, and is not kept.
//
// A Lane that is open needs no automation yet; the Project has it from its first point on
// (AUT-11). Those of a parameter that is on no track are Main's.
//
// UI thread only. What it is given must outlive it.
class LanesModel {
public:
    using Destination = engine::ModulationDestination;

    LanesModel(ProjectSession& session, engine::Engine& engine, ModulationModel& modulation);

    // ---- Which are open ------------------------------------------------------------------
    struct Open {
        Destination destination;
        int taller = 0; // than a Lane starts
        friend bool operator==(const Open&, const Open&) = default;
    };
    // Those of a track, or of Main, from the top; none while they are folded away.
    [[nodiscard]] std::vector<Open> open(engine::TrackId track);
    [[nodiscard]] bool is_open(const Destination& destination);
    // Those of Main and the Returns, which have no row.
    [[nodiscard]] std::vector<Open> without_row();
    // Opens it under those of its track; says why it cannot be automated.
    std::string show(const Destination& destination);
    void close(const Destination& destination);
    void set_taller(const Destination& destination, int taller);
    // The Lanes of a track that has a row are folded away, or unfolded: those open before, or
    // else those with automation. Without either there is still the way to open one.
    void switch_track(engine::TrackId track);
    [[nodiscard]] bool unfolded(engine::TrackId track) const;
    // Opens every Lane that there is, on all tracks.
    void show_all_automated();
    // For the computer to remember (UI-125): those that are open or folded away, by text_of(),
    // and the tracks whose are unfolded. What is not there any more is left out.
    [[nodiscard]] std::vector<TimelineLook::Lane> remembered();
    [[nodiscard]] std::vector<std::uint64_t> remembered_unfolded();
    void open_again(const std::vector<TimelineLook::Lane>& lanes,
                    const std::vector<std::uint64_t>& unfolded);
    // A Destination as a word, good for its Project only, and back.
    [[nodiscard]] static std::string text_of(const Destination& destination);
    [[nodiscard]] static std::optional<Destination> destination_from(std::string_view text);
    // Where it is: main_track for what is on no track.
    [[nodiscard]] engine::TrackId track_of(const Destination& destination) const;
    // How many parameters of the track have automation.
    [[nodiscard]] std::size_t automated(engine::TrackId track) const;

    // A parameter that a Lane can be opened for.
    struct Offer {
        Destination destination;
        std::string name;
        std::string of{}; // its Device, or what else it is part of; none for the track's own
        bool automated = false;
        bool open = false;
        friend bool operator==(const Offer&, const Offer&) = default;
    };
    // Every one of the track, those with automation first, and otherwise in the order of the
    // window: its strip, its Devices, its Sources.
    [[nodiscard]] std::vector<Offer> offers(engine::TrackId track);

    // ---- What one shows ------------------------------------------------------------------
    enum class State {
        empty,  // no automation yet
        counts,
        rests,  // its track is with the Grid (AUT-9)
        held,   // a hand has the control (AUT-10)
        driven, // a Range mapping sets the control, and the Lane does nothing (AUT-8)
    };
    struct LaneView {
        std::string name;
        std::string of{};
        std::string value; // of the control now
        State state = State::empty;
        std::string by{}; // the tag of the Source, where one drives it
        engine::AutomationPoints points{};
        engine::DestinationRange range{};
        double level = 0.0; // the control's own, in the Destination's units
        double now = 0.0;   // what it shows, in the same: the hand's, where one holds it
        ControlModulation modulation{};
        friend bool operator==(const LaneView&, const LaneView&) = default;
    };
    // None if it is not there, or its range is not known, as while its plugin is not loaded.
    [[nodiscard]] std::optional<LaneView> view(const Destination& destination) const;
    // What the state is called: "Held", "F1 drives it". Nothing for one that counts.
    [[nodiscard]] static std::string state_text(const LaneView& view);
    // A value in the Destination's own units as its control says it, and back: none if that is
    // no value of it.
    [[nodiscard]] std::string text(const Destination& destination, double value) const;
    [[nodiscard]] std::optional<double> value(const Destination& destination,
                                              std::string_view text) const;

    // ---- Edits: why nothing came of it, or nothing ---------------------------------------
    // None take the automation away, and leave the control at its own value (AUT-19).
    std::string set_points(const Destination& destination, const engine::AutomationPoints& points,
                           const char* name);
    std::string remove(const Destination& destination);
    void release(const Destination& destination) { modulation_.release(destination); }

private:
    struct Named {
        std::string name;
        std::string of;
    };
    [[nodiscard]] Named named(const Destination& destination, std::string name) const;
    [[nodiscard]] std::vector<Destination> all_of(engine::TrackId track) const;
    [[nodiscard]] bool rests(const Destination& destination) const;
    // The names of a switch's or a list's values; none for a number.
    [[nodiscard]] std::vector<std::string>
    value_names(const Destination& destination, const ModulationModel::ControlView& control) const;
    [[nodiscard]] bool has_row(engine::TrackId track) const;
    // Forgets those of another Project, and what has gone.
    void look_after();

    ProjectSession& session_;
    engine::Engine& engine_;
    ModulationModel& modulation_;
    std::vector<Open> open_;
    std::vector<engine::TrackId> unfolded_;
    std::uint64_t generation_ = 0;
};

} // namespace evenflow::app
