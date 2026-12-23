// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tab_head.hpp"

#include <evenflow/app/perform_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// The lower area in Perform (UI-103, UI-104): the selected track's controls, or its Devices,
// as large tiles. As many rows show as there is height for.
//
// The model must outlive the view.
class PerformView final : public juce::Component, private juce::Timer {
public:
    enum class Shown { controls, devices };

    // The least height, for one row, and what it wants, for two.
    static constexpr int min_height = 62;
    static constexpr int wanted_height = 112;

    explicit PerformView(PerformModel& model);
    ~PerformView() override;
    PerformView(const PerformView&) = delete;
    PerformView& operator=(const PerformView&) = delete;
    PerformView(PerformView&&) = delete;
    PerformView& operator=(PerformView&&) = delete;

    // Tells the user why something was not done.
    std::function<void(const std::string&)> on_message;

    void show(Shown shown);
    // For the row of the tabs: the track, and *Clear sound* with how many tiles there is no
    // room for.
    [[nodiscard]] juce::Component& head() { return head_; }
    [[nodiscard]] juce::Component& tools() { return tools_; }

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    class ControlTile;
    class DeviceBox;
    class Tools final : public juce::Component {
    public:
        Tools();
        void resized() override;
        juce::Label more;
        juce::TextButton clear{"Clear sound"};
    };

    void timerCallback() override;
    void refresh();
    void say(const std::string& message) const;
    void show_controls();
    void show_devices();
    // Lays them out, so many in a row at most.
    void place(const std::vector<juce::Component*>& tiles, int across, int least_height,
               int most_height);

    PerformModel& model_;
    Shown shown_ = Shown::controls;
    TabHead head_{"Perform", "Track in Perform", "Kind of track"};
    Tools tools_;
    std::vector<std::unique_ptr<ControlTile>> controls_;
    std::vector<std::unique_ptr<DeviceBox>> devices_;
    juce::String empty_; // said in place of the tiles
};

} // namespace evenflow::app
