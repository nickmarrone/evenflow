// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "frozen_parts.hpp"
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

class OpenStack;

// The Chain tab (UI-82): the selected track's Devices as a row of cards, in signal order.
// While a Stack is open, what is around the cards is an OpenStack (UI-84).
//
// A picker or menu stays open while the Grid changes under it: the choice is
// made on the track it was opened for, found by id when it is made, and does
// nothing, saying so, if that track is gone or another Project is open. The
// view only draws and forwards; ChainModel decides. Trouble is said in the row of
// the tabs, never in a dialog (UI-22).
//
// Nothing here takes the keyboard focus, so Space still plays and stops after
// a click.
//
// The models, the catalog and the key listener must outlive the view.
class ChainView final : public juce::Component,
                        private juce::Timer,
                        private juce::AsyncUpdater {
public:
    static constexpr int card_height = 58; // of a card of the old kind
    // A picker with more plugins than this groups them by vendor.
    static constexpr std::size_t flat_menu_limit = 12;

    // Copies a Layer for Paste (PRJ-42).
    std::function<std::string(engine::LayerId)> on_copy_layer;
    // Tune voices, for the pitch and gate device of a chain (TUN-1).
    std::function<void(const ChainModel::Target&)> on_tune_voices;
    // Another name for a pitch table of this CV output, or none to take it away (DEV-10).
    // Returns why it did not work, or nothing.
    std::function<std::string(const std::string& output, const std::string& table,
                              const std::optional<std::string>& name)>
        on_change_table;
    // Shows this Device of the selected track, in the Stack it is in, and selects it.
    void go_to(engine::DeviceId device);
    // The Layer of a Stack, opened.
    void go_to(engine::LayerId layer, engine::DeviceId stack);
    // Duplicate and Delete, for the devices selected.
    void duplicate_selected();
    void remove_selected();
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

    // The Devices of a frozen track are shown and cannot be changed (UI-164). It must outlive
    // this.
    void show_freezing(FreezeModel& freezing) { freezing_ = &freezing; }

    // A card is dragged out of the chain, to another track, dropped there, or is back.
    enum class DragAway { over, drop, back };
    std::function<void(engine::DeviceId, juce::Point<int> screen, DragAway)> on_drag_away;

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
    void add_midi_effect_items(juce::PopupMenu& menu);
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
    // A menu of `names`, "None" first when `none` says so, with `current` ticked. Of those that
    // are `taken`, which has who uses each, only the current one can be picked.
    void show_names(juce::Component& under, const std::vector<std::string>& names,
                    const std::optional<std::string>& current, const juce::String& none,
                    PickName chosen, const TrackItems& tracks = {},
                    const std::vector<std::string>& taken = {},
                    const std::function<void(juce::PopupMenu&)>& last = {});

    void show_frozen();

    ChainModel& model_;
    ModulationModel& modulation_;
    FreezeModel* freezing_ = nullptr;
    FrozenCard frozen_;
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
    std::unique_ptr<OpenStack> open_stack_; // around the cards while one is open (UI-84)
    std::unique_ptr<TabHead> head_;
    std::unique_ptr<Tools> tools_;
};

} // namespace evenflow::app
