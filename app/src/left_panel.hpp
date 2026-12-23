// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "fold_button.hpp"

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/engine.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The panel at the left of the Grid and the lower area (UI-59): the Modulation Sources in
// groups that fold (UI-90), and under them the CV outputs with their voltages. A click on a
// Source selects it, which shows its tab. Folded, it keeps the Sources' tags and a small bar
// for each CV output.
//
// The model and the engine must outlive the panel.
class LeftPanel final : public juce::Component, private juce::Timer {
public:
    // `cv_outputs` are those the audio runs with.
    LeftPanel(ModulationModel& model, const engine::Engine& engine,
              std::function<std::vector<engine::CvOutput>()> cv_outputs);
    ~LeftPanel() override;

    LeftPanel(const LeftPanel&) = delete;
    LeftPanel& operator=(const LeftPanel&) = delete;
    LeftPanel(LeftPanel&&) = delete;
    LeftPanel& operator=(LeftPanel&&) = delete;

    void show_open(bool open);
    std::function<void()> on_fold;
    // What an edit said, if it was not made.
    std::function<void(const std::string& message)> on_message;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    class SourceRow;
    class GroupHead;
    class CvList;
    using Kind = ModulationModel::SourceGroup::Kind;

    void timerCallback() override;
    void sync();
    void rebuild();
    void layout_sources();
    void show_source_menu(const ModulationModel::SourceItem& source, juce::Component& at);
    void show_add_menu(Kind group, juce::Component& at);
    [[nodiscard]] bool folded(Kind group) const
    {
        return folded_[static_cast<std::size_t>(group)];
    }

    ModulationModel& model_;
    const engine::Engine& engine_;
    std::function<std::vector<engine::CvOutput>()> cv_outputs_;
    FoldButton fold_{"left panel"};
    juce::Viewport viewport_;
    juce::Component list_;
    std::vector<ModulationModel::SourceGroup> groups_;
    std::string structure_; // what the rows were made for
    std::vector<std::unique_ptr<GroupHead>> heads_; // one for each group
    std::vector<std::vector<std::unique_ptr<SourceRow>>> rows_; // of each group
    juce::Viewport cv_viewport_;
    std::unique_ptr<CvList> cv_;
    std::array<bool, 3> folded_{};
    bool open_ = false;
};

} // namespace evenflow::app
