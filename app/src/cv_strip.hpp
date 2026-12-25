// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "cv_jack.hpp"
#include "fold_button.hpp"
#include "named_row.hpp"
#include "power_button.hpp"
#include "setting_cell.hpp"

#include <evenflow/app/cv_layout.hpp>
#include <evenflow/app/cv_patch_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace evenflow::app {

// A module of the CV tab (TOOL-41): its head, its jacks, its settings, and a picture where that
// helps to understand it. Folded, its tag, its name, and its jacks.
class CvStrip final : public juce::Component {
public:
    CvStrip(ModulationModel& modulation, CvPatchModel& patch, ModulationModel::Target target,
            const CvPatchModel::Card& card, bool folded);
    ~CvStrip() override;
    CvStrip(const CvStrip&) = delete;
    CvStrip& operator=(const CvStrip&) = delete;
    CvStrip(CvStrip&&) = delete;
    CvStrip& operator=(CvStrip&&) = delete;

    [[nodiscard]] engine::ModulatorId id() const noexcept { return card_.id; }
    [[nodiscard]] const CvPatchModel::Card& card() const noexcept { return card_; }
    [[nodiscard]] bool folded() const noexcept { return folded_; }
    // Whether this one can go on showing the card; if not, it has other parts and is made anew.
    [[nodiscard]] bool fits(const CvPatchModel::Card& card, bool folded) const;
    void show(const CvPatchModel::Card& card, bool selected);
    // The voltages now, more often than the rest.
    void show_voltages();
    [[nodiscard]] ModuleContent content() const;
    void lay_out(const ModulePlan& plan);
    [[nodiscard]] const std::vector<std::unique_ptr<CvJack>>& jacks() const noexcept
    {
        return jacks_;
    }

    std::function<void()> on_fold;
    std::function<void(juce::Component& at)> on_menu;
    std::function<void()> on_select;
    // By its head, to another place. The event is the strip's.
    std::function<void(const juce::MouseEvent&)> on_drag;
    std::function<void(const juce::MouseEvent&)> on_drop;
    std::function<void(const std::string& message)> on_message;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    // The picture of a module, which follows the card.
    class Picture : public juce::Component {
    public:
        virtual void show(const CvPatchModel::Card& card) = 0;
        virtual void show_voltages() {}
    };

private:
    struct Cell { // a setting, with its jack if CV can move it
        std::size_t index = 0;
        std::unique_ptr<SettingCell> cell;
        CvJack* jack = nullptr;
    };
    struct ChoiceRow {
        std::unique_ptr<ChoiceBox> box;
        std::unique_ptr<NamedRow> row;
    };

    CvJack& add_jack(CvJack::What what, const juce::String& name);
    void make_settings();
    void done(const std::string& message) const;
    [[nodiscard]] bool of_channel(std::size_t setting) const;

    ModulationModel& modulation_;
    CvPatchModel& patch_;
    ModulationModel::Target target_;
    CvPatchModel::Card card_;
    bool folded_ = false;
    bool selected_ = false;
    bool dragged_ = false;
    ModulePlan plan_;
    PowerButton power_;
    FoldButton fold_;
    juce::TextButton menu_{juce::String(juce::CharPointer_UTF8("\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2"))};
    std::vector<std::unique_ptr<CvJack>> jacks_;
    // In the order of the plan: the inputs that are at the side, those of the channels, and the
    // outputs with that of the mix first.
    std::vector<CvJack*> inputs_;
    std::vector<CvJack*> outputs_;
    std::vector<Cell> cells_;
    std::vector<ChoiceRow> choices_;
    std::vector<juce::String> now_; // under each output
    std::unique_ptr<Picture> picture_;
};

} // namespace evenflow::app
