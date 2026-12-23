// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/recording.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace evenflow::app {

// Record (REC-1, UI-130): takes down what is played in the Grid, and writes it into the
// Timeline as one undo step when it ends (REC-6).
//
// UI thread only. The editor and the engine must outlive it.
class RecordModel {
public:
    enum class State : std::uint8_t {
        off,
        waits,   // for the transport to run
        records,
    };
    using Surroundings = std::function<engine::DestinationSurroundings()>;

    RecordModel(ProjectEditor& editor, engine::Engine& engine)
        : editor_(editor), engine_(engine)
    {
    }

    // What the values of the controls depend on.
    void set_surroundings(Surroundings around) { around_ = std::move(around); }

    [[nodiscard]] State state() const noexcept;
    // Switches it on, or off, which ends the recording. Under Lock it is not switched on.
    void toggle();

    // Call regularly, often enough that the engine's queue does not fill up (REC-9).
    void poll();
    // Ends it at once and writes what there is, for when the Project is about to go.
    void finish();

    // The Project with what is recorded up to now, for the recovery copy; none if there is
    // nothing.
    [[nodiscard]] std::optional<engine::Project> project_so_far() const;

    // What there is to say about the last recording once it has ended, and whether it has put
    // something on the Timeline. Once.
    struct Result {
        std::string message;
        bool written = false;
    };
    [[nodiscard]] std::optional<Result> take_result();

private:
    void drain();
    void write(engine::Tick until);
    [[nodiscard]] engine::DestinationSurroundings around() const
    {
        return around_ ? around_() : engine::DestinationSurroundings{};
    }

    ProjectEditor& editor_;
    engine::Engine& engine_;
    Surroundings around_;
    std::optional<engine::Recording> recording_;
    // It is switched off, and the engine is to say up to where it goes: the polls since then.
    std::optional<int> ending_;
    std::optional<Result> result_;
};

} // namespace evenflow::app
