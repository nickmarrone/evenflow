// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// Mappings above each other, each with a strength, Invert and a button that removes it: those on
// a CV level (TOOL-34), or those from a module (*Goes to* on its strip).
class MappingList final : public juce::Component {
public:
    static constexpr int row_height = 29;
    static constexpr int width = 392;

    MappingList(ModulationModel& modulation, std::function<void(std::string message)> done);
    ~MappingList() override;
    MappingList(const MappingList&) = delete;
    MappingList& operator=(const MappingList&) = delete;
    MappingList(MappingList&&) = delete;
    MappingList& operator=(MappingList&&) = delete;

    void show(const std::vector<ModulationModel::Incoming>& now);
    [[nodiscard]] std::size_t rows() const noexcept { return rows_.size(); }

private:
    class Row;
    ModulationModel& modulation_;
    std::function<void(std::string)> done_;
    std::vector<engine::AmountId> ids_;
    std::vector<std::unique_ptr<Row>> rows_;
};

} // namespace evenflow::app
