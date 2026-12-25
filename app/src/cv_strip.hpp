// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "cv_jack.hpp"
#include "fold_button.hpp"
#include "mapping_list.hpp"
#include "name_field.hpp"
#include "named_row.hpp"
#include "power_button.hpp"
#include "setting_cell.hpp"

#include <evenflow/app/cv_layout.hpp>
#include <evenflow/app/cv_patch_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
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
    // Folds out the list of where it goes, or in again.
    void show_goes_to(bool on);
    // The voltages now, more often than the rest.
    void show_voltages();
    [[nodiscard]] ModuleContent content() const;
    void lay_out(const ModulePlan& plan);
    // Not while it has parts that have no place yet.
    [[nodiscard]] bool laid_out() const noexcept { return laid_out_; }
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
    // The settings are others now, as for another segment: these jacks are new.
    std::function<void(CvJack&)> on_new_jack;
    std::function<void()> on_pick;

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
        // Of one that is drawn on: what stands in the head of the strip, lit where it is on;
        // the least width, and how many rows have two outputs each beside them.
        struct Button {
            const char* name;
            const char* tip;
            std::optional<bool> on;
            std::function<void()> press;
            const char* title = nullptr; // where a setting has that name too
        };
        [[nodiscard]] virtual std::vector<Button> buttons() { return {}; }
        [[nodiscard]] virtual int least_width() const { return 0; }
        [[nodiscard]] virtual std::size_t output_rows() const { return 0; }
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
    void make_choices();
    void show_head();
    void show_names();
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
    bool laid_out_ = false;
    std::vector<std::unique_ptr<NameField>> names_; // of the channels of Keyframes
    std::vector<std::unique_ptr<juce::TextButton>> head_; // of the picture
    std::size_t fixed_jacks_ = 0; // those before the jacks of the settings
    std::unique_ptr<Picture> picture_;
    // Where its outputs go.
    bool goes_to_shown_ = false;
    juce::Viewport goes_to_view_;
    MappingList goes_to_{modulation_, [this](const std::string& message) { done(message); }};
};

} // namespace evenflow::app
