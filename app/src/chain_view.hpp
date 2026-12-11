// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <string>

namespace evenflow::app {

// The chain area under the Grid (UI-4): the selected track's Instrument, with
// a picker that adds, replaces and removes it (TRK-1, PLG-4). A MIDI Track
// shows its Instrument by name, or says it is missing (PLG-50); an Audio Track
// says it has none.
//
// The picker is a menu of the instruments the scan found, by vendor when there
// are many. It stays open while the Grid changes under it: the choice is made
// on the track it was opened for, found by id when it is made, and does
// nothing, saying so, if that track is gone or another Project is open. The
// view only draws and forwards; ChainModel decides. Trouble is said in the line
// under the buttons, never in a dialog (UI-22).
//
// The model and the catalog must outlive the view.
class ChainView final : public juce::Component, private juce::Timer {
public:
    static constexpr int preferred_height = 44;
    // A picker with more instruments than this groups them by vendor.
    static constexpr std::size_t flat_menu_limit = 12;

    ChainView(ChainModel& model, const PluginCatalog& catalog);
    ~ChainView() override;

    ChainView(const ChainView&) = delete;
    ChainView& operator=(const ChainView&) = delete;
    ChainView(ChainView&&) = delete;
    ChainView& operator=(ChainView&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void show_picker();
    void choose(const ChainModel::Target& target, const InstrumentChoice& choice);
    void remove(const ChainModel::Target& target);
    void refresh();

    ChainModel& model_;
    const PluginCatalog& catalog_;
    ChainModel::View view_;
    std::string message_;
    juce::TextButton pick_{"Choose..."};
    juce::TextButton remove_{"Remove"};
};

} // namespace evenflow::app
