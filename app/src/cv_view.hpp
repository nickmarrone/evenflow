// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "cv_strip.hpp"
#include "tab_head.hpp"
#include "voltage_panel.hpp"

#include <evenflow/app/cv_layout.hpp>
#include <evenflow/engine/scope_settings.hpp>
#include <evenflow/app/cv_patch_model.hpp>
#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace evenflow::app {

// The CV tab (TOOL-32, TOOL-41, TOOL-68): the modules of the selected track, or of the Project,
// as strips in rows. What comes in from outside stands at the left and what they drive at the
// right, both still while the strips scroll between them. Cables are pulled from jack to jack,
// or patched with the menu of a jack.
//
// The models must outlive it.
class CvView final : public juce::Component, private juce::Timer {
public:
    CvView(ProjectSession& session, ModulationModel& modulation);
    ~CvView() override;
    CvView(const CvView&) = delete;
    CvView& operator=(const CvView&) = delete;
    CvView(CvView&&) = delete;
    CvView& operator=(CvView&&) = delete;

    // For the row of the tabs: whose CV it is, and the buttons beside the tabs.
    [[nodiscard]] juce::Component& head() noexcept { return head_; }
    [[nodiscard]] juce::Component& tools() noexcept { return tools_; }

    // Brings the strip of this module into sight, open and selected, if it is one of these.
    void go_to(engine::ModulatorId module);
    // The module whose strip is outlined, for Copy; Duplicate and Delete do that to it.
    [[nodiscard]] std::optional<engine::ModulatorId> selected() const noexcept
    {
        return selected_;
    }
    void duplicate_selected();
    void remove_selected();
    // Puts back the cable in the hand; false if there is none.
    bool cancel_drag();
    // The Scope (TOOL-62): whether that point is over it, in the coordinates of the view; shows
    // it that a jack is there; and what goes into it. The button opens and closes it.
    std::function<bool(juce::Point<int> at)> is_over_scope;
    std::function<void(bool offered)> on_offer_scope;
    std::function<void(const engine::ScopeSignal&)> on_scope;
    std::function<void(bool open)> on_open_scope;
    void show_scope(bool open) { tools_.scope_.setToggleState(open, juce::dontSendNotification); }

    // What an edit said, if it was not made.
    std::function<void(const std::string& message)> on_message;
    // All the settings and the mappings of one.
    std::function<void(engine::ModulatorId module)> on_details;

    void refresh();
    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;

private:
    class Cables;
    class Rack;
    // The jacks at one side, by what they belong to.
    class Side final : public juce::Component {
    public:
        explicit Side(bool at_left) : at_left_(at_left) {}
        // Makes them anew where they are not these.
        void show(std::vector<CvJack::What> jacks, const std::function<void(CvJack&)>& wire);
        [[nodiscard]] const std::vector<std::unique_ptr<CvJack>>& jacks() const noexcept
        {
            return jacks_;
        }
        [[nodiscard]] int wanted_height() const { return height_; }
        void paint(juce::Graphics& g) override;
        void resized() override;

    private:
        struct Line {
            juce::String text;
            int y = 0;
            bool heading = false;
        };
        bool at_left_ = false;
        std::vector<std::unique_ptr<CvJack>> jacks_;
        std::vector<Line> lines_;
        int height_ = 0;
    };
    class Tools final : public juce::Component {
    public:
        explicit Tools(CvView& view);
        ~Tools() override;
        void resized() override;
        // The tags of the modules, in their order; each leads to its strip.
        void show_tags(const CvPatchModel::View& now);

    private:
        class Tag;
        CvView& view_;
        std::vector<std::unique_ptr<Tag>> tags_;

    public:
        juce::TextButton track_;
        juce::TextButton project_{"Project"};
        juce::TextButton add_{"+ CV module"};
        juce::TextButton scope_{"Scope"};
    };
    struct Drag {
        CvJack::What from;
        std::optional<CvPatchModel::CableId> moves{}; // of the plug that was pulled out
        juce::Point<int> at{};
    };
    struct Hung { // a cable with both ends in the tab
        CvPatchModel::Cable cable;
        CvJack* from = nullptr;
        CvJack* to = nullptr;
        look::Source kind = look::Source::note;
    };

    void timerCallback() override;
    [[nodiscard]] ModulationModel::Target target() const;
    void lay_out_rack();
    void show_plugs();
    void wire(CvJack& jack);
    void wire(CvStrip& strip);
    // Once the strip that asks for it, which may be made anew, is done with what it does.
    void refresh_soon();
    void done(const std::string& message);
    void select(engine::ModulatorId module);

    [[nodiscard]] std::vector<CvJack*> jacks() const;
    // Where the middle of a jack is in this view, if it is in sight.
    [[nodiscard]] std::optional<juce::Point<int>> place_of(const CvJack& jack) const;
    // What the cable in the hand would show in the Scope, if it is over that.
    [[nodiscard]] std::optional<engine::ScopeSignal> for_scope() const;
    // What letting go of the cable in the hand would do, in words.
    [[nodiscard]] juce::String on_letting_go() const;
    [[nodiscard]] CvJack* jack_at(juce::Point<int> at) const;
    [[nodiscard]] look::Source kind_of(const CvJack::What& what) const;
    [[nodiscard]] std::string name_of(const CvPatchModel::End& end, bool output) const;
    void drag(CvJack& jack, const juce::MouseEvent& event);
    void drop();
    // Whether what is in the hand can go in there.
    [[nodiscard]] bool takes(const CvJack::What& there) const;
    [[nodiscard]] bool fits(const CvPatchModel::Output& output,
                            const CvPatchModel::Input& input) const;
    void offer_jacks();
    void show_jack_menu(CvJack& jack);
    void show_module_menu(engine::ModulatorId module, juce::Component& at);
    void show_add_menu();

    ModulationModel& modulation_;
    CvPatchModel patch_;
    ProjectSession& session_;
    VoltagePanel voltage_;
    CvPatchModel::View view_;
    ModulationModel::Target shown_;
    bool of_project_ = false;
    std::set<engine::ModulatorId> folded_;
    std::set<engine::ModulatorId> goes_to_; // those that show where they go
    std::optional<engine::ModulatorId> selected_;
    std::optional<engine::ModulationSource> followed_; // that the model had selected last
    TabHead head_;
    Tools tools_{*this};
    std::unique_ptr<Rack> rack_;
    RackPlan plan_;
    juce::Viewport middle_;
    juce::Viewport left_scroll_;
    juce::Viewport right_scroll_;
    Side left_{true};
    Side right_{false};
    std::vector<std::unique_ptr<CvStrip>> strips_;
    std::vector<Hung> hung_;
    std::optional<Drag> drag_;
    std::unique_ptr<Cables> cables_; // over all of it
};

} // namespace evenflow::app
