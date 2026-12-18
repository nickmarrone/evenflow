// SPDX-License-Identifier: AGPL-3.0-or-later

// The generic parameter panel's model (PLG-20): which parameters it lists,
// the search, and the edit that sends a value to the plugin. The plugin is a
// fake here; tests/plugins/parameter_panel_test.cpp does it with a real one.

#include <evenflow/app/parameter_panel_model.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using evenflow::app::ParameterPanelModel;
using evenflow::app::ParameterSource;
using evenflow::engine::DeviceId;
using evenflow::engine::PluginParameter;

namespace {

constexpr DeviceId device{7};

PluginParameter parameter(std::uint32_t id, std::string name, double min, double max,
                          double default_value, std::string module = {})
{
    PluginParameter result;
    result.id = id;
    result.name = std::move(name);
    result.module = std::move(module);
    result.min = min;
    result.max = max;
    result.default_value = default_value;
    result.value = default_value;
    return result;
}

// A plugin that publishes some parameters and remembers what it was sent.
struct FakePlugin {
    std::vector<PluginParameter> parameters;
    std::vector<std::pair<std::uint32_t, double>> sent;
    int lists = 0;
    bool accepts = true;
    DeviceId expected = device;

    ParameterSource source()
    {
        return ParameterSource{
            .list = [this](DeviceId which) {
                ++lists;
                return which == expected ? parameters : std::vector<PluginParameter>{};
            },
            .set = [this](DeviceId which, std::uint32_t id, double value) {
                if (which != expected || !accepts) {
                    return false;
                }
                sent.emplace_back(id, value);
                return true;
            }};
    }
};

FakePlugin synth()
{
    FakePlugin plugin;
    auto mode = parameter(2, "Filter Mode", 0.0, 3.0, 1.0, "Filter");
    mode.stepped = true;
    auto hidden = parameter(5, "Secret", 0.0, 1.0, 0.0);
    hidden.hidden = true;
    auto meter = parameter(6, "Output Meter", 0.0, 1.0, 0.0);
    meter.read_only = true;
    plugin.parameters = {parameter(0, "Cutoff", 20.0, 20000.0, 1000.0, "Filter"),
                         parameter(1, "Resonance", 0.0, 1.0, 0.25, "Filter"), mode, hidden, meter,
                         parameter(3, "Reverb Mix", 0.0, 1.0, 0.5, "Effects")};
    return plugin;
}

std::vector<std::uint32_t> ids(const ParameterPanelModel& model)
{
    std::vector<std::uint32_t> result;
    for (const auto& row : model.view().rows) {
        result.push_back(row.id);
    }
    return result;
}

} // namespace

TEST_CASE("The panel lists every parameter except hidden and read-only ones, in the plugin's order",
          "[app][PLG-20]")
{
    FakePlugin plugin = synth();
    ParameterPanelModel model(plugin.source());
    CHECK_FALSE(model.view().open);
    model.open(device, "Synth");

    const auto view = model.view();
    CHECK(view.open);
    CHECK(view.title == "Synth");
    CHECK(view.message.empty());
    CHECK(ids(model) == std::vector<std::uint32_t>{0, 1, 2, 3});
    CHECK(view.listed == 4);
    CHECK(view.rows[0].name == "Cutoff");
    CHECK(view.rows[0].module == "Filter");
    CHECK(view.rows[0].control.min == 20.0);
    CHECK(view.rows[0].control.max == 20000.0);
    CHECK(view.rows[0].control.default_value == 1000.0);
    CHECK(view.rows[0].value == 1000.0);
    CHECK_FALSE(view.rows[0].stepped);
    CHECK(view.rows[2].stepped);
    CHECK(view.rows[2].control.decimals == 0);
}

TEST_CASE("The panel follows a value that changes in the plugin, within its range",
          "[app][PLG-22]")
{
    FakePlugin plugin = synth();
    ParameterSource source = plugin.source();
    std::optional<double> resonance = 0.75;
    source.value = [&resonance](DeviceId which, std::uint32_t id) {
        return which == device && id == 1 ? resonance : std::nullopt;
    };
    ParameterPanelModel model(source);
    model.open(device, "Synth");
    CHECK(model.view().rows[0].value == 1000.0); // not known: as it was read
    CHECK(model.view().rows[1].value == 0.75);
    resonance = 7.0;
    CHECK(model.view().rows[1].value == 1.0);
    resonance = std::nullopt; // the plugin is gone
    CHECK(model.view().rows[1].value == 0.25);
    CHECK(plugin.lists == 1);
}

TEST_CASE("The search keeps the parameters whose name or group has every word typed, in any case",
          "[app][PLG-20]")
{
    FakePlugin plugin = synth();
    ParameterPanelModel model(plugin.source());
    model.open(device, "Synth");

    model.set_search("cut");
    CHECK(ids(model) == std::vector<std::uint32_t>{0});
    CHECK(model.view().search == "cut");
    CHECK(model.view().listed == 4); // how many there are, not how many match

    model.set_search("RESO");
    CHECK(ids(model) == std::vector<std::uint32_t>{1});
    // The group counts too, and so do several words, in any order.
    model.set_search("filter");
    CHECK(ids(model) == std::vector<std::uint32_t>{0, 1, 2});
    model.set_search("  mode   filter ");
    CHECK(ids(model) == std::vector<std::uint32_t>{2});
    model.set_search("nothing like this");
    CHECK(ids(model).empty());
    CHECK(model.view().message == "No parameter matches the search.");
    // Hidden and read-only ones are not found either.
    model.set_search("secret");
    CHECK(ids(model).empty());
    model.set_search("meter");
    CHECK(ids(model).empty());
    // Clearing it lists them all again.
    model.set_search("");
    CHECK(ids(model) == std::vector<std::uint32_t>{0, 1, 2, 3});
    CHECK(model.view().message.empty());
}

TEST_CASE("Changing a value sends it to the plugin, within its range, and shows it",
          "[app][PLG-20]")
{
    FakePlugin plugin = synth();
    ParameterPanelModel model(plugin.source());
    model.open(device, "Synth");

    CHECK(model.set_value(0, 440.0).empty());
    REQUIRE(plugin.sent.size() == 1);
    CHECK(plugin.sent[0] == std::pair<std::uint32_t, double>{0, 440.0});
    CHECK(model.view().rows[0].value == 440.0);

    // Beyond the range it is the nearest end.
    CHECK(model.set_value(1, 7.0).empty());
    CHECK(plugin.sent.back() == std::pair<std::uint32_t, double>{1, 1.0});
    CHECK(model.set_value(1, -3.0).empty());
    CHECK(plugin.sent.back() == std::pair<std::uint32_t, double>{1, 0.0});
    // A stepped parameter takes whole numbers.
    CHECK(model.set_value(2, 2.4).empty());
    CHECK(plugin.sent.back() == std::pair<std::uint32_t, double>{2, 2.0});
    CHECK(model.view().rows[2].value == 2.0);

    // Back to the plugin's default.
    CHECK(model.reset(0).empty());
    CHECK(plugin.sent.back() == std::pair<std::uint32_t, double>{0, 1000.0});
    CHECK(model.view().rows[0].value == 1000.0);

    // The search leaves the values alone.
    model.set_search("reverb");
    CHECK(model.set_value(3, 0.9).empty());
    CHECK(model.view().rows[0].value == 0.9);
}

TEST_CASE("A value is sent only for a listed parameter, and a refusal is said and changes nothing",
          "[app][PLG-20]")
{
    FakePlugin plugin = synth();
    ParameterPanelModel model(plugin.source());

    // Nothing is open yet.
    CHECK_FALSE(model.set_value(0, 1.0).empty());

    model.open(device, "Synth");
    // Hidden, read-only, unknown and not-a-number are not sent.
    CHECK_FALSE(model.set_value(5, 1.0).empty());
    CHECK_FALSE(model.set_value(6, 1.0).empty());
    CHECK_FALSE(model.set_value(99, 1.0).empty());
    CHECK_FALSE(model.set_value(0, std::nan("")).empty());
    CHECK(plugin.sent.empty());

    plugin.accepts = false;
    const std::string said = model.set_value(0, 500.0);
    CHECK_FALSE(said.empty());
    CHECK(plugin.sent.empty());
    CHECK(model.view().rows[0].value == 1000.0);
    // The panel carries on once the plugin takes values again.
    plugin.accepts = true;
    CHECK(model.set_value(0, 500.0).empty());
    CHECK(model.view().rows[0].value == 500.0);
}

TEST_CASE("A parameter can be mapped while a Source is picked, if it has a range to move in",
          "[app][PLG-20][MOD-6][MOD-10]")
{
    FakePlugin plugin = synth();
    for (PluginParameter& each : plugin.parameters) {
        each.max = each.id == 1 ? each.min : each.max;
    }
    ParameterSource source = plugin.source();
    bool picked = false;
    std::vector<std::uint32_t> mapped;
    source.mapping = [&picked] { return picked; };
    source.map = [&mapped](DeviceId, std::uint32_t id) {
        mapped.push_back(id);
        return std::string();
    };
    source.modulation = [](DeviceId, std::uint32_t id) {
        return evenflow::app::ControlModulation{
            .modulated = id == 0, .driven = id == 2, .now = id == 0 ? 440.0 : 1.5};
    };
    ParameterPanelModel model(source);
    model.open(device, "Synth");
    for (const auto& row : model.view().rows) {
        CHECK_FALSE(row.mappable);
    }
    picked = true;
    for (const auto& row : model.view().rows) {
        CHECK(row.mappable == (row.id != 1));
        CHECK(row.modulation.modulated == (row.id == 0));
        CHECK(row.modulation.driven == (row.id == 2));
    }
    CHECK(model.view().rows[0].modulation.now == std::optional(440.0));
    CHECK(model.map(0).empty());
    CHECK_FALSE(model.map(5).empty()); // hidden
    CHECK(mapped == std::vector<std::uint32_t>{0});

    // A Range mapping sets it, so the control cannot (MOD-5).
    CHECK_FALSE(model.set_value(2, 3.0).empty());
    CHECK_FALSE(model.reset(2).empty());
    CHECK(model.set_value(0, 500.0).empty());
    CHECK(plugin.sent.size() == 1);
}

TEST_CASE("A plugin with no parameters, or none loaded, says so", "[app][PLG-20]")
{
    FakePlugin plugin;
    ParameterPanelModel model(plugin.source());
    model.open(device, "Empty");
    CHECK(ids(model).empty());
    CHECK(model.view().open);
    CHECK_FALSE(model.view().message.empty());

    // Only hidden ones: the same.
    auto hidden = parameter(1, "Hidden", 0.0, 1.0, 0.0);
    hidden.hidden = true;
    plugin.parameters = {hidden};
    model.open(device, "Hidden only");
    CHECK(ids(model).empty());
    CHECK(model.view().listed == 0);
    CHECK_FALSE(model.view().message.empty());

    // A device the engine has no plugin for.
    model.open(DeviceId{99}, "Gone");
    CHECK(ids(model).empty());
    CHECK_FALSE(model.view().message.empty());
}

TEST_CASE("Opening again, or refreshing, reads the plugin's values anew and keeps the search",
          "[app][PLG-20]")
{
    FakePlugin plugin = synth();
    ParameterPanelModel model(plugin.source());
    model.open(device, "Synth");
    model.set_search("reverb");
    CHECK(plugin.lists == 1);

    plugin.parameters.back().value = 0.1;
    model.refresh();
    CHECK(plugin.lists == 2);
    CHECK(model.view().rows.at(0).value == 0.1);
    CHECK(model.view().search == "reverb");

    // Another device starts with no search.
    model.open(device, "Synth again");
    CHECK(model.view().search.empty());
    CHECK(model.view().title == "Synth again");

    model.close();
    CHECK_FALSE(model.view().open);
    CHECK(model.view().rows.empty());
    CHECK_FALSE(model.set_value(0, 1.0).empty());
}
