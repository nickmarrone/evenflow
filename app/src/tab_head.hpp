// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"

#include <evenflow/engine/project.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>
#include <vector>

namespace evenflow::app {

// What a tab of the lower area shows, said in the row of the tabs (UI-80): its name, large,
// with its colour before it, and what it is.
class TabHead final : public juce::Component, public PaintsParts {
public:
    // `title` is the tab's; the other two are what the parts are called.
    TabHead(const juce::String& title, juce::String name_part, juce::String kind_part);

    void show(const juce::String& name, const juce::String& kind,
              std::optional<engine::Colour> colour = std::nullopt);
    void paint(juce::Graphics& g) override;
    std::vector<PaintedPart> painted_parts() const override;

private:
    [[nodiscard]] juce::Rectangle<int> name_area() const;
    [[nodiscard]] juce::Rectangle<int> kind_area() const;

    juce::String name_part_;
    juce::String kind_part_;
    juce::String name_;
    juce::String kind_;
    std::optional<engine::Colour> colour_;
};

} // namespace evenflow::app
