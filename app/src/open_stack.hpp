// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/presets_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>

namespace evenflow::app {

// What the Chain tab has around the cards while a Stack is open (UI-84, UI-32): the path,
// with what is the whole Stack's; the rows of its Layers and, under them, their zones
// (UI-33); and its Macros. The chain of the Layer shown is its owner's: it goes in
// chain_area(). It lies over the owner, and lets the mouse through where it has nothing.
//
// It only draws and forwards; the models decide.
class OpenStack final : public juce::Component, public PaintsParts {
public:
    // What its parts work with. The models must outlive it.
    struct Desk {
        ChainModel& chain;
        ModulationModel& modulation;
        PresetsModel& presets;
        std::function<void(std::string)> done; // what an edit said, or nothing
        std::function<std::string(engine::LayerId)> copy_layer;
    };

    explicit OpenStack(Desk desk);
    ~OpenStack() override;

    // Shows the Stack that `view` is in. Hidden without one.
    void show(const ChainModel::View& view);
    [[nodiscard]] juce::Rectangle<int> chain_area() const { return chain_; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;

private:
    class PathBar;
    class LayerRow;
    class LayerList;
    class Zones;
    class MacroRow;
    class MacroList;

    Desk desk_;
    std::unique_ptr<PathBar> path_;
    std::unique_ptr<LayerList> layers_;
    std::unique_ptr<Zones> zones_;
    std::unique_ptr<MacroList> macros_;
    juce::Rectangle<int> left_;
    juce::Rectangle<int> chain_;
    juce::Rectangle<int> chain_title_area_;
    juce::String chain_title_;
};

} // namespace evenflow::app
