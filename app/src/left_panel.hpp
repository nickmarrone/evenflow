// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "fold_button.hpp"
#include "look_and_feel.hpp"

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

    // The jack of a Source in Patch view (UI-94), in the panel's own coordinates. One that is
    // scrolled away or in a folded group is not in sight; its cables end where it would be.
    struct SourceJack {
        engine::ModulationSource source;
        std::string name;
        std::string tag;
        look::Source kind = look::Source::note;
        juce::Point<int> at;
        bool in_sight = true;
        friend bool operator==(const SourceJack&, const SourceJack&) = default;
    };
    // Large voltages in Perform (UI-102).
    void show_large(bool large);
    void show_jacks(bool jacks);
    [[nodiscard]] std::vector<SourceJack> jacks() const;
    // The wheel over a jack.
    void scroll(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel);
    std::function<void(const engine::ModulationSource&)> on_select;
    std::function<void()> on_fold;
    // The browser stands in the same place, behind a tab (BRW-1). It must outlive the panel.
    void add_browser(juce::Component& browser);
    void show_browser(bool shown);
    std::function<void(bool shown)> on_browser; // a tab, or the glass of the folded panel
    std::function<void(int width)> on_width_dragged; // while the browser is open
    // What an edit said, if it was not made.
    std::function<void(const std::string& message)> on_message;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    class SourceRow;
    class GroupHead;
    class CvList;
    class Glass;
    class Edge;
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
    TabButton cv_tab_{"CV"};
    TabButton browser_tab_{"Browser"};
    std::unique_ptr<Glass> glass_;
    std::unique_ptr<Edge> edge_;
    juce::Component* browser_ = nullptr;
    bool browser_shown_ = false;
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
    bool large_ = false;
    bool jacks_ = false;
};

} // namespace evenflow::app
