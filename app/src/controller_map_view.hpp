// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tab_head.hpp"

#include <evenflow/app/controller_map_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// The Mappings tab, which is there while controllers are mapped (UI-158): what to do now, and
// the list of all that is mapped, where each can be changed and removed (MAP-11).
//
// The model must outlive the view.
class ControllerMapView final : public juce::Component, private juce::Timer {
public:
    explicit ControllerMapView(ControllerMapModel& model);
    ~ControllerMapView() override;
    ControllerMapView(const ControllerMapView&) = delete;
    ControllerMapView& operator=(const ControllerMapView&) = delete;
    ControllerMapView(ControllerMapView&&) = delete;
    ControllerMapView& operator=(ControllerMapView&&) = delete;

    [[nodiscard]] TabHead& head() { return head_; }
    std::function<void(const std::string&)> on_message;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    class Row;
    class Rows;
    void timerCallback() override;
    void show_state();
    void say(const std::string& message);

    ControllerMapModel& model_;
    TabHead head_{"Mappings", "Mappings shown", "What is mapped"};
    juce::Label prompt_;
    juce::Label moved_;
    juce::Label already_;
    juce::TextButton block_{"Map a block of pads"};
    juce::TextButton switch_{"Map a switch..."};
    juce::TextButton command_{"Map a command..."};
    juce::TextButton done_{"Done"};
    juce::Label empty_;
    std::unique_ptr<Rows> rows_;
    juce::Viewport scroll_;
};

} // namespace evenflow::app
