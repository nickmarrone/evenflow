// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "fold_button.hpp"

#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace evenflow::app {

// The panel at the left of the Grid and the lower area (UI-50): the Modulators of the
// Project and of the selected track. A click selects one, which shows its tab. Folded,
// it is a thin strip with the button that opens it.
//
// The model must outlive the panel.
class LeftPanel final : public juce::Component, private juce::Timer {
public:
    explicit LeftPanel(ModulationModel& model);
    ~LeftPanel() override;

    LeftPanel(const LeftPanel&) = delete;
    LeftPanel& operator=(const LeftPanel&) = delete;
    LeftPanel(LeftPanel&&) = delete;
    LeftPanel& operator=(LeftPanel&&) = delete;

    void show_open(bool open);
    std::function<void()> on_fold;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    struct Row {
        engine::ModulatorId id{};
        juce::String name;
        friend bool operator==(const Row&, const Row&) = default;
    };

    void timerCallback() override;
    void sync();

    ModulationModel& model_;
    FoldButton fold_{"left panel"};
    juce::Viewport viewport_;
    juce::Component list_;
    std::vector<Row> rows_;
    std::vector<std::unique_ptr<juce::TextButton>> buttons_;
    bool open_ = false;
};

} // namespace evenflow::app
