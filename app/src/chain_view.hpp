// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"
#include "parameter_panel.hpp"
#include "tab_head.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/plugin_editors_model.hpp>
#include <evenflow/app/presets_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace evenflow::app {

// The chain area (UI-4): the selected track's devices as a row of cards, in
// signal order, with room beside them for the track's Modulators later.
//
//   track name | Instrument | MIDI out | effects... | CV level devices... | clock devices... | add
//
// A MIDI Track shows its Instrument (TRK-1, PLG-4), picked from the instruments
// the scan found or the pitch and gate device (CV-10), and, beside it, the MIDI
// output port and channel its notes go to while it has no Instrument (TRK-12).
// The pitch and gate device has three more cards: the CV outputs of its pitch,
// gate and velocity, and sliders for its settings (CV-11..CV-14). Audio effects (PLG-4) are picked
// from the effects the scan found. A CV level device (CV-20) has a CV output
// to send to and a slider for its level in volts (UI-21), which an LFO can be
// mapped to (MOD-10, MOD-13). A clock output device
// (CV-30) has a CV output, a rate and a pulse width (CV-31). The add buttons
// stay in view at the right; the cards scroll sideways when they do not fit.
// An Instrument and each effect have a Parameters button, which opens the
// generic parameter panel for that plugin in a window of its own (PLG-20), and an
// Editor button, which opens the plugin's own window (PLG-30).
//
// A picker or menu stays open while the Grid changes under it: the choice is
// made on the track it was opened for, found by id when it is made, and does
// nothing, saying so, if that track is gone or another Project is open. The
// view only draws and forwards; ChainModel decides. Trouble is said under the
// track's name, never in a dialog (UI-22).
//
// Nothing here takes the keyboard focus, so Space still plays and stops after
// a click.
//
// The models, the catalog and the key listener must outlive the view.
class ChainView final : public juce::Component,
                        private juce::Timer,
                        private juce::AsyncUpdater {
public:
    // What the detail area gives the chain: cards of card_height (some, with
    // more than two rows of settings, are taller), the room under them for the
    // sideways scroll bar, and a little air.
    static constexpr int card_height = 58;
    static constexpr int preferred_height = 92;
    // A picker with more plugins than this groups them by vendor.
    static constexpr std::size_t flat_menu_limit = 12;

    // Copies a Layer for Paste (PRJ-42).
    std::function<std::string(engine::LayerId)> on_copy_layer;
    // Shows this Device of the selected track, in the Stack it is in, and selects it.
    void go_to(engine::DeviceId device);
    // Duplicate, for the devices selected.
    void duplicate_selected();
    // Says why something could not be done, or nothing.
    void say(const std::string& message) { done(message); }

    // The parameter window passes the keys it does not use to `keys`.
    // A CV level's card maps to it through `modulation` (MOD-10).
    ChainView(ChainModel& model, ModulationModel& modulation, PluginEditorsModel& editors, PresetsModel& presets,
              const PluginCatalog& catalog, juce::KeyListener& keys);
    ~ChainView() override;

    ChainView(const ChainView&) = delete;
    ChainView& operator=(const ChainView&) = delete;
    ChainView(ChainView&&) = delete;
    ChainView& operator=(ChainView&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

    // What stands in the row of the tabs while the chain is shown: the track's name, and the
    // strip of the whole chain with the buttons. The view keeps them.
    [[nodiscard]] juce::Component& head();
    [[nodiscard]] juce::Component& tools();

    // Brings the cards up to date with the model now (they follow it five
    // times a second on their own, and after an edit).
    void refresh();

    // The row of cards and what is on it; only chain_view.cpp knows them.
    class Card;
    class Strip;
    class Tools;
    class Scroll;

private:
    void timerCallback() override;
    void handleAsyncUpdate() override;

    // What an edit said; the cards follow the model once this call is over.
    void done(std::string message);

    using Chosen = std::function<std::string(const ChainModel::Target&, const PluginChoice&)>;
    // A picker over `plugins` (grouped by vendor when there are many), under
    // `under`, for the track `target`.
    // `first` adds items ahead of the plugins, if given.
    void show_plugins(juce::Component& under, const ChainModel::Target& target,
                      const std::vector<PluginChoice>& plugins,
                      const std::vector<PluginGroup>& groups, const std::string& current_id,
                      Chosen chosen, const std::function<void(juce::PopupMenu&)>& first = {});
    void show_instruments(juce::Component& under);
    // Opens the parameter panel for the plugin of `device`, under `title`.
    void show_parameters(engine::DeviceId device, const std::string& title);
    void show_effects(juce::Component& under);
    // Everything the chain takes (UI-82).
    void show_devices(juce::Component& under);
    void add_cv_items(juce::PopupMenu& menu);
    void show_whole_chain();
    // A card is dragged to another place among the effects.
    void drag_device(const ChainModel::Target& target, engine::DeviceId device,
                     juce::Point<int> at, bool dropped);
    // Scrolls the cards of the device with this title into sight, if there is one.
    void show_card(const juce::String& title);
    // What a menu of names does with the one picked, or with none; and with a track.
    using PickName = std::function<std::string(const std::optional<std::string>&)>;
    using PickTrack = std::function<std::string(engine::TrackId)>;
    // The tracks a menu offers after its names, and the one that is ticked.
    struct TrackItems {
        std::vector<TrackChoice> tracks;
        std::optional<engine::TrackId> current;
        PickTrack chosen;
    };
    // A menu of `names`, "None" first when `none` says so, with `current` ticked.
    void show_names(juce::Component& under, const std::vector<std::string>& names,
                    const std::optional<std::string>& current, const juce::String& none,
                    PickName chosen, const TrackItems& tracks = {});

    ChainModel& model_;
    ModulationModel& modulation_;
    PluginEditorsModel& editors_;
    PresetsModel& presets_;
    const PluginCatalog& catalog_;
    juce::KeyListener& keys_;
    ChainModel::View view_;
    // What the parameter window shows; the window goes first.
    ParameterPanelModel parameters_;
    std::unique_ptr<ParameterWindow> parameter_window_;
    // What the cards were built for: they are rebuilt when it changes.
    std::string structure_;
    std::string message_;
    // The folded cards, and the parts of cards, by their Devices' ids. Not saved (UI-81).
    std::set<std::string> folded_;
    std::set<std::string> met_; // shown before, open or folded
    juce::TextButton add_{"+ Device"};
    juce::TextButton stack_these_{"Stack these"};
    std::unique_ptr<Scroll> viewport_;
    std::unique_ptr<Strip> strip_;
    std::unique_ptr<TabHead> head_;
    std::unique_ptr<Tools> tools_;
};

} // namespace evenflow::app
