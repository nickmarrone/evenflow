// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/control_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace evenflow::app {

// Where the panel gets a plugin's parameters and sends its values: the
// engine's, or a stand-in in a test.
struct ParameterSource {
    // The parameters the plugin of a device publishes, with current values;
    // empty if there is none to ask.
    std::function<std::vector<engine::PluginParameter>(engine::DeviceId)> list;
    // Sends a value to the plugin; false if it could not be sent.
    std::function<bool(engine::DeviceId, std::uint32_t, double)> set;
};

// The engine's plugins. The engine must outlive the source.
[[nodiscard]] ParameterSource parameters_of(engine::Engine& engine);

// What the generic parameter panel shows and does (PLG-20): every parameter a
// plugin publishes except those it marks hidden or read-only, searchable by
// name or group, each with a value the user can change. Without widgets.
//
// A change is sent to the plugin at once, as the value moves, and reaches it as
// a parameter event (PLG-23); the engine hands it to the audio thread without
// blocking (RT-1). The values are not part of the Project, so no change is an
// undo step or an unsaved change (the plugin's state is #49). The panel reads
// the plugin's values when it is opened and on refresh(); it does not follow the
// plugin's own editor, which is later work (PLG-22). The parameters are
// not yet Destinations (MOD-*).
//
// Nothing here throws. UI thread only.
class ParameterPanelModel {
public:
    explicit ParameterPanelModel(ParameterSource source);

    // One parameter in the list.
    struct Row {
        // The plugin's id for it.
        std::uint32_t id = 0;
        std::string name;
        // The group the plugin puts it in; may be empty.
        std::string module;
        // The value as the panel last knew it, within the range.
        double value = 0.0;
        bool stepped = false;
        // Its range, default and how many digits to show; the value's control.
        ControlSpec control;
    };

    struct View {
        // The panel has a plugin to show.
        bool open = false;
        std::string title;
        // What the user typed to search, as typed.
        std::string search;
        // The parameters that match the search, in the plugin's order.
        std::vector<Row> rows;
        // How many parameters the plugin has to list, matching or not.
        std::size_t listed = 0;
        // Why there is nothing in the list, or empty.
        std::string message;
    };

    // Shows the plugin of `device` under `title`, asking it for its parameters,
    // and clears the search. A device with no plugin loaded shows an empty list
    // saying so.
    void open(engine::DeviceId device, std::string title);
    // Shows nothing.
    void close();
    // Reads the values of the open plugin's parameters again, keeping the search.
    void refresh();

    // The search: words that each have to be in the name or group of a
    // parameter, in any case and any order. Empty shows them all.
    void set_search(std::string text);

    // Sets a parameter's value, within its range (a stepped parameter's to a
    // whole number), and sends it to the plugin. Returns a message for the
    // user, or an empty string: it says why nothing was sent for a parameter
    // that is not listed, a value that is not a number, or a plugin that cannot
    // take it.
    std::string set_value(std::uint32_t id, double value);
    // Sets a parameter to the plugin's default for it.
    std::string reset(std::uint32_t id);

    [[nodiscard]] View view() const;

private:
    struct Parameter {
        engine::PluginParameter info;
        double value = 0.0;
    };
    void load();
    [[nodiscard]] Parameter* find(std::uint32_t id);

    ParameterSource source_;
    bool open_ = false;
    engine::DeviceId device_{};
    std::string title_;
    std::string search_;
    // What the plugin publishes to list: hidden and read-only ones left out.
    std::vector<Parameter> parameters_;
};

} // namespace evenflow::app
