// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "left_panel.hpp"
#include "painted_parts.hpp"
#include "source_tags.hpp"

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/patch_cable.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// Lies over the whole window in Patch view (UI-94): the jacks at the Sources of the left
// panel and at every control that can be mapped, the mappings as cables between them
// (UI-95), and the labels of what is out of sight (UI-97). It takes the mouse at the jacks
// and the labels only. A drag from a jack maps, moves or removes (UI-96).
//
// The jacks of the controls are their SourceTags, which keep the room for them.
//
// The model and the left panel must outlive it.
class PatchView final : public juce::Component,
                        public PaintsParts,
                        public juce::TooltipClient,
                        private juce::Timer {
public:
    PatchView(ModulationModel& model, LeftPanel& sources);
    ~PatchView() override;

    PatchView(const PatchView&) = delete;
    PatchView& operator=(const PatchView&) = delete;
    PatchView(PatchView&&) = delete;
    PatchView& operator=(PatchView&&) = delete;

    // `all`: the cables of every Source, not only of the selected one. The opacity is in
    // percent.
    void show(bool on, bool all, int opacity);
    // Puts back what is in the hand; false if nothing is.
    bool cancel_drag();

    // Asks for this much room for the labels, and says where they get it, in this view.
    std::function<juce::Rectangle<int>(int wanted)> label_room;
    std::function<void(const engine::ModulationDestination&)> on_go;
    // The tag of the Source selected, as it changes; empty for none.
    std::function<void(const juce::String&)> on_selected;
    // What an edit said, if it was not made.
    std::function<void(const std::string& message)> on_message;

    void paint(juce::Graphics& g) override;
    bool hitTest(int x, int y) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;
    juce::String getTooltip() override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;

private:
    using Cable = ModulationModel::CableView;

    // Where a mapping can go to.
    struct Jack {
        engine::ModulationDestination destination;
        juce::Point<int> at;
        look::Source kind = look::Source::note; // of the plug in it
        juce::String tag;                       // empty: none
        int more = 0;
        bool held = false; // Release stands there instead (MOD-25)
        friend bool operator==(const Jack&, const Jack&) = default;
    };
    struct Hung {
        juce::Point<int> from;
        juce::Point<int> to;
        look::Source kind = look::Source::note;
        bool strong = false;
        juce::String name;
        friend bool operator==(const Hung&, const Hung&) = default;
    };
    // At the end of a cable to what is not in sight; the last may stand for several.
    struct Label {
        juce::Rectangle<int> bounds;
        engine::ModulationSource source;
        look::Source kind = look::Source::note;
        juce::String tag;
        juce::String name;
        std::vector<engine::ModulationDestination> to;
        friend bool operator==(const Label&, const Label&) = default;
    };
    struct Drawn {
        std::vector<LeftPanel::SourceJack> sources;
        std::vector<Jack> jacks;
        std::vector<Hung> cables;
        std::vector<Label> labels;
        friend bool operator==(const Drawn&, const Drawn&) = default;
    };
    // What is in the hand: a new cable of a Source or of a Destination, or the plug of the
    // mappings `off` that one. Kept by what it is, as the views may be made anew meanwhile.
    struct Drag {
        std::optional<engine::ModulationSource> source{};
        std::optional<engine::ModulationDestination> destination{};
        std::vector<Cable> off{};
        juce::Point<int> at{};
        bool moved = false;
    };

    void timerCallback() override;
    void refresh();
    [[nodiscard]] Drawn drawn() const;
    // For the cables to what is not in sight, as many as there is room for.
    [[nodiscard]] std::vector<Label> labels_for(const std::vector<Cable>& away) const;
    [[nodiscard]] const Jack* jack_at(juce::Point<int> at) const;
    [[nodiscard]] const LeftPanel::SourceJack* source_at(juce::Point<int> at) const;
    [[nodiscard]] const Label* label_at(juce::Point<int> at) const;
    [[nodiscard]] SourceTag* tag_of(const engine::ModulationDestination& destination) const;
    [[nodiscard]] bool can_go(const Jack& jack) const;
    [[nodiscard]] bool can_go(const LeftPanel::SourceJack& jack) const;
    void drop(const Drag& drag);
    void with_one_of(const std::vector<Cable>& cables, std::function<void(engine::AmountId)> act);
    void done(const std::string& message);
    void paint_cable(juce::Graphics& g, juce::Point<int> from, juce::Point<int> to,
                     look::Source kind, std::size_t number, bool strong) const;
    void paint_drag(juce::Graphics& g) const;

    ModulationModel& model_;
    LeftPanel& sources_;
    bool all_ = false;
    int opacity_ = 60;
    Drawn drawn_;
    std::optional<juce::String> selected_tag_;
    std::optional<Drag> drag_;
};

} // namespace evenflow::app
