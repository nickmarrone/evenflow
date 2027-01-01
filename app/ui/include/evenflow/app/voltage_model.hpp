// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/record_model.hpp>

#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The panel Recording a voltage (REC-40 to REC-42, TOOL-73): what an output is recorded into,
// and whether its module has a copy for each voice.
//
// The session and the other model must outlive it.
class VoltageModel {
public:
    using As = RecordModel::Voltage::As;

    VoltageModel(ProjectSession& session, ModulationModel& modulation)
        : session_(session), modulation_(modulation)
    {
    }

    // `target` has its module, if it is of one.
    void open(const engine::ModulationSource& output, const ModulationModel::Target& target);
    [[nodiscard]] const std::optional<engine::ModulationSource>& output() const noexcept
    {
        return output_;
    }
    // "LFO 1: Out". Empty once it is gone.
    [[nodiscard]] std::string title() const;

    [[nodiscard]] As as() const noexcept { return as_; }
    void set_as(As as);
    // What it can be recorded into that way: the Destinations it moves, the tracks whose clips
    // can have it, or the Audio Tracks; and which of them is chosen.
    [[nodiscard]] std::vector<std::string> into() const;
    [[nodiscard]] std::size_t chosen() const;
    void choose(std::size_t into);
    // Why there is nothing to record it into that way, or what comes of it.
    [[nodiscard]] std::string about() const;

    [[nodiscard]] bool armed() const;
    std::string set_armed(bool armed);

    // None if its module can have no copies.
    [[nodiscard]] std::optional<bool> per_voice() const;
    std::string set_per_voice(bool per_voice);
    // Of its cables that carry the most recent note only; empty without one.
    [[nodiscard]] std::string mono() const;

private:
    struct Into {
        RecordModel::Voltage voltage;
        std::string name;
    };
    [[nodiscard]] std::vector<Into> all() const;
    [[nodiscard]] std::vector<engine::ModulationDestination> moves() const;
    std::string arm_again(bool was);

    ProjectSession& session_;
    ModulationModel& modulation_;
    std::optional<engine::ModulationSource> output_;
    ModulationModel::Target target_{};
    As as_ = As::lane;
    std::optional<RecordModel::Voltage> chosen_;
};

} // namespace evenflow::app
