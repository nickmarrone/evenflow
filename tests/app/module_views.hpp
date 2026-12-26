// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the tests of the CV modules ask of the ModulationModel, by kind.

#include <evenflow/app/modulation_model.hpp>

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/modulator.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <variant>
#include <vector>

namespace evenflow::test {

template <class Kind>
struct ShownModule : app::ModulationModel::ModuleView {
    [[nodiscard]] const Kind& settings() const { return std::get<Kind>(modulator.kind); }
};

// Those of one kind, in the order of the view.
template <class Kind>
[[nodiscard]] std::vector<ShownModule<Kind>> of_kind(const app::ModulationModel::View& view)
{
    std::vector<ShownModule<Kind>> found;
    for (const app::ModulationModel::ModuleView& module : view.modules) {
        if (std::holds_alternative<Kind>(module.modulator.kind)) {
            found.push_back({module});
        }
    }
    return found;
}

[[nodiscard]] inline app::ModulationModel::TriggerView
started_by(const app::ModulationModel& model, engine::ModulatorId module)
{
    const app::ModulationModel::Triggers triggers = model.triggers(module);
    return triggers.all.at(triggers.now);
}

// The place of a note value in its list.
[[nodiscard]] inline double place_of(const engine::LfoCycle& cycle)
{
    const auto found = std::ranges::find(engine::lfo_cycle_words, cycle,
                                         [](const auto& word) { return word.value; });
    return static_cast<double>(found - engine::lfo_cycle_words.begin());
}

} // namespace evenflow::test
