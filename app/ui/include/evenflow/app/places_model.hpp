// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The places of the Timeline, as they are shown and edited, and going to them (TLN-14 to
// TLN-17). Edits return why nothing changed, or nothing; going is no edit, so Lock does not hold
// it back (UI-168).
//
// What it is given must outlive it.
class PlacesModel {
public:
    PlacesModel(ProjectEditor& editor, engine::Engine& engine) noexcept;

    struct View {
        engine::PlaceId id{};
        engine::Tick at = 0;
        std::string name; // "Place 2" where it has none, by its number
        std::optional<engine::Colour> colour{};
        bool stops = false;
        bool waits = false; // it is gone to at the next boundary
        friend bool operator==(const View&, const View&) = default;
    };
    // From the start of the Timeline on.
    [[nodiscard]] std::vector<View> places() const;
    [[nodiscard]] engine::Tick position() const;
    // Which one is waited for, and the ticks until it is there.
    struct Waiting {
        View place;
        engine::Tick left = 0;
        friend bool operator==(const Waiting&, const Waiting&) = default;
    };
    [[nodiscard]] std::optional<Waiting> waiting() const;

    // At the position, also while it plays or records. Where there is one it says so.
    std::string add_here() { return add(position()); }
    std::string add(engine::Tick at);
    // Where another is it cannot go, and stays. Returns where it is now.
    engine::Tick move(engine::PlaceId place, engine::Tick to, Gesture gesture = {});
    std::string rename(engine::PlaceId place, const std::string& name);
    std::string set_colour(engine::PlaceId place, std::optional<engine::Colour> colour);
    std::string set_stops(engine::PlaceId place, bool stops);
    std::string remove(engine::PlaceId place);

    // At once while stopped; while it plays, on the next boundary of the global quantization.
    // The one that is waited for is not gone to after all.
    void go(engine::PlaceId place);
    // By its number along the Timeline, from 0. False if there is none.
    bool go_to_number(std::size_t number);
    // From the position, or from the one that is waited for. While it plays, just after a place
    // the one before that is meant. False if there is none.
    bool go_to_next();
    bool go_to_previous();
    void stay();

    // The loop range from there to the next place, or behind the last one to the end of the
    // Timeline.
    std::string loop_from(engine::PlaceId place);

private:
    [[nodiscard]] const engine::Place* find(engine::PlaceId place) const;

    ProjectEditor& editor_;
    engine::Project& project_;
    engine::Engine& engine_;
};

} // namespace evenflow::app
