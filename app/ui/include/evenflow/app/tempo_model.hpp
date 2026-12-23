// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The changes of the tempo and of the time signature along the Timeline, as their two rows show
// and edit them (TMP-1, TMP-8, TMP-9, TMP-12). Edits return why nothing changed, or nothing.
//
// What it is given must outlive it.
class TempoModel {
public:
    enum class Row : std::uint8_t { tempo, time_signature };

    TempoModel(ProjectEditor& editor, engine::Engine& engine);

    struct Change {
        engine::Tick tick = 0;
        std::string text; // "124.00", "7/8"
        double value = 0.0; // of a tempo, in BPM
        bool ramps = false;
        friend bool operator==(const Change&, const Change&) = default;
    };
    [[nodiscard]] std::vector<Change> changes(Row row) const;

    // Whether the changes count, rest while a clock is followed (TMP-7), or are held against
    // until their release (TMP-11).
    enum class State : std::uint8_t { counts, rests, held };
    [[nodiscard]] State state(Row row) const;
    // What is heard at the position.
    [[nodiscard]] std::string heard(Row row) const;
    void release(Row row);

    // The start of a bar that is nearest.
    [[nodiscard]] engine::Tick to_bar(engine::Tick tick) const;
    // How long the bars are there.
    [[nodiscard]] engine::Tick bar_at(engine::Tick tick) const;
    [[nodiscard]] engine::Tick position() const;

    // One more, with the value heard there; in a ramp, which goes on behind it.
    std::string add(Row row, engine::Tick tick);
    // The first one stays at tick 0, and none goes past another: where it cannot go, it stays.
    // Returns where it is now.
    engine::Tick move(Row row, engine::Tick from, engine::Tick to, Gesture gesture = {});
    std::string set_text(Row row, engine::Tick tick, const std::string& text);
    std::string set_ramps(engine::Tick tick, bool ramps);
    std::string remove(Row row, engine::Tick tick);

private:
    [[nodiscard]] const engine::TempoMap& song() const { return project_.tempo_map(); }

    ProjectEditor& editor_;
    engine::Project& project_;
    engine::Engine& engine_;
};

} // namespace evenflow::app
