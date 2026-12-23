// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "setting_cell.hpp"

#include <evenflow/app/modulation_model.hpp>

#include <functional>
#include <string>
#include <vector>

namespace evenflow::app {

// One thing in the Source tab that a Modulator is set by (UI-91): a setting in a cell, or a
// button of the tab's. They stand in columns, in this order.
struct SourceSetting {
    enum class What : std::uint8_t { cell, press, reseed };
    What what = What::cell;
    int column = 0;
    SettingCell::Setting setting;
    std::string shown_name; // where the setting's own is too long
    std::string tip;
    bool enabled = true;
    // Each returns a message for the user, or an empty string.
    std::function<std::string(double value, Gesture gesture)> set;
    std::function<std::string()> map; // empty where nothing can move it
};

// The settings of the Source selected in `view`, if it is a Modulator or a Macro; what they
// do goes to `model`, which must outlive them.
[[nodiscard]] std::vector<SourceSetting> source_settings(ModulationModel& model,
                                                         const ModulationModel::View& view);

} // namespace evenflow::app
