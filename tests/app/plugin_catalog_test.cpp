// SPDX-License-Identifier: AGPL-3.0-or-later

// What the picker lists and what the chain area says about an Instrument
// (PLG-1, PLG-4, PLG-50).

#include "plugin_test_support.hpp"

#include <evenflow/app/plugin_catalog.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace evenflow::app;
using evenflow::engine::PluginDevice;
using evenflow::engine::PluginFormat;
using evenflow::engine::PluginInfo;
using evenflow::engine::ScanFailure;
using evenflow::engine::ScanFailureKind;
using evenflow::test::found_plugin;
using evenflow::test_plugins::Kind;

namespace {

PluginInfo instrument(std::string name, std::string vendor)
{
    PluginInfo plugin;
    plugin.id = "test." + name + "." + vendor;
    plugin.name = std::move(name);
    plugin.vendor = std::move(vendor);
    plugin.features = {"instrument", "synthesizer"};
    return plugin;
}

PluginScanResult found(std::vector<PluginInfo> plugins)
{
    PluginScanResult result;
    result.report.plugins = std::move(plugins);
    return result;
}

std::vector<std::string> names(const std::vector<InstrumentChoice>& choices)
{
    std::vector<std::string> result;
    for (const InstrumentChoice& choice : choices) {
        result.push_back(choice.name);
    }
    return result;
}

} // namespace

TEST_CASE("The picker lists instruments only", "[app][PLG-4]")
{
    PluginCatalog catalog;
    catalog.scan_done(found({found_plugin(Kind::recorder_instrument), found_plugin(Kind::recorder_effect),
                             found_plugin(Kind::crash)}));

    const auto choices = catalog.instruments();

    // The effect is not offered, though the scan found it.
    CHECK(catalog.plugins().size() == 3);
    REQUIRE(choices.size() == 2);
    for (const InstrumentChoice& choice : choices) {
        CHECK(choice.id != "org.evenflow.test.recorder-effect");
    }
}

TEST_CASE("Instruments are sorted by name without regard to case", "[app][PLG-4]")
{
    PluginCatalog catalog;
    catalog.scan_done(found({instrument("zebra", "A"), instrument("Bass", "B"),
                             instrument("acid", "C"), instrument("Bass", "A")}));

    CHECK(names(catalog.instruments())
          == std::vector<std::string>{"acid", "Bass", "Bass", "zebra"});
    // The same name: by vendor.
    CHECK(catalog.instruments()[1].vendor == "A");
    CHECK(catalog.instruments()[2].vendor == "B");
}

TEST_CASE("Instruments are grouped by vendor, those with none last", "[app][PLG-4]")
{
    PluginCatalog catalog;
    catalog.scan_done(found({instrument("Pad", "Zeta"), instrument("Lead", ""),
                             instrument("Bass", "alpha"), instrument("Keys", "Alpha"),
                             instrument("Organ", "Zeta")}));

    const auto groups = catalog.instrument_groups();

    REQUIRE(groups.size() == 3);
    // One group for a vendor spelt in two cases.
    CHECK(groups[0].vendor == "alpha");
    CHECK(names(groups[0].plugins) == std::vector<std::string>{"Bass", "Keys"});
    CHECK(groups[1].vendor == "Zeta");
    CHECK(names(groups[1].plugins) == std::vector<std::string>{"Organ", "Pad"});
    CHECK(groups[2].vendor == "Other");
    CHECK(names(groups[2].plugins) == std::vector<std::string>{"Lead"});
}

PluginInfo effect(std::string name, std::string vendor)
{
    PluginInfo plugin = instrument(std::move(name), std::move(vendor));
    plugin.features = {"audio-effect", "stereo"};
    return plugin;
}

TEST_CASE("The effect picker lists audio effects only, sorted and grouped by vendor",
          "[app][PLG-4]")
{
    PluginCatalog catalog;
    catalog.scan_done(found({found_plugin(Kind::recorder_instrument), instrument("Lead", "A"),
                             effect("Verb", "Zeta"), effect("delay", "Alpha"), effect("Comp", "alpha"),
                             effect("Tape", "")}));

    // The instruments are not offered, though the scan found them.
    CHECK(names(catalog.effects())
          == std::vector<std::string>{"Comp", "delay", "Tape", "Verb"});
    const auto groups = catalog.effect_groups();
    REQUIRE(groups.size() == 3);
    CHECK(groups[0].vendor == "alpha");
    CHECK(names(groups[0].plugins) == std::vector<std::string>{"Comp", "delay"});
    CHECK(groups[1].vendor == "Zeta");
    CHECK(groups[2].vendor == "Other");
    // And the instrument picker does not offer the effects.
    CHECK(catalog.instruments().size() == 2);
}

TEST_CASE("A plugin is found by format and id", "[app][PLG-1]")
{
    PluginCatalog catalog;
    catalog.scan_done(found({found_plugin(Kind::recorder_instrument)}));

    CHECK(catalog.find(PluginFormat::clap, "org.evenflow.test.recorder-instrument") != nullptr);
    CHECK(catalog.find(PluginFormat::clap, "org.evenflow.test.nothing") == nullptr);
}

TEST_CASE("An Instrument says whether it can play", "[app][PLG-50]")
{
    const PluginDevice device{.plugin_id = "org.evenflow.test.recorder-instrument",
                              .name = "Recorder"};
    PluginCatalog catalog;
    using State = InstrumentStatus::State;

    SECTION("before the scan has landed it is not known")
    {
        catalog.begin_scan();
        CHECK(catalog.status_of(device).state == State::scanning);
    }
    SECTION("found by the scan it is ready, under its name")
    {
        catalog.scan_done(found({found_plugin(Kind::recorder_instrument)}));
        const InstrumentStatus status = catalog.status_of(device);
        CHECK(status.state == State::ready);
        CHECK(status.text == "Recorder");
    }
    SECTION("not found, it is said so, by the name the Project kept")
    {
        catalog.scan_done(found({found_plugin(Kind::crash)}));
        const InstrumentStatus status = catalog.status_of(device);
        CHECK(status.state == State::not_found);
        CHECK(status.text.find("Recorder") != std::string::npos);
        CHECK(status.text.find("not found") != std::string::npos);
    }
    SECTION("found, but with no Sandbox program it cannot play")
    {
        catalog.set_host_available(false);
        catalog.scan_done(found({found_plugin(Kind::recorder_instrument)}));
        CHECK(catalog.status_of(device).state == State::no_host);
    }
}

TEST_CASE("Trouble the scan had is put in words, a line for each file", "[app][PLG-2][UI-22]")
{
    PluginScanResult result;
    result.report.failures.push_back({"/plugins/broken.clap", ScanFailureKind::load_failed,
                                      "not a CLAP plugin"});
    result.report.failures.push_back({"/plugins/crashy.clap", ScanFailureKind::crashed, "crashed"});
    result.report.disabled.push_back({"/plugins/crashy.clap", ScanFailureKind::crashed, "crashed"});
    result.report.failures.push_back({"/plugins/stopped.clap", ScanFailureKind::cancelled, ""});
    PluginCatalog catalog;

    catalog.scan_done(result);
    const auto problems = catalog.problems();

    // The file that is disabled is said once, as disabled; a cancelled one is no trouble.
    REQUIRE(problems.size() == 2);
    const auto mentions = [&](std::string_view file) {
        return std::ranges::count_if(problems, [&](const std::string& line) {
            return line.find(file) != std::string::npos;
        });
    };
    CHECK(mentions("broken.clap") == 1);
    CHECK(mentions("crashy.clap") == 1);
    CHECK(mentions("stopped.clap") == 0);
    CHECK(problems[0].find("disabled") != std::string::npos);
}

TEST_CASE("A scan without trouble has no problems", "[app][UI-22]")
{
    PluginCatalog catalog;
    catalog.scan_done(found({found_plugin(Kind::recorder_instrument)}));
    CHECK(catalog.problems().empty());
}

TEST_CASE("Many problems are cut to a few lines that say how many more", "[app][UI-22]")
{
    PluginScanResult result;
    for (int i = 0; i < 20; ++i) {
        result.report.failures.push_back({"/plugins/f" + std::to_string(i) + ".clap",
                                          ScanFailureKind::load_failed, "no"});
    }
    PluginCatalog catalog;
    catalog.set_setup_problems({"The program x was not found."});

    catalog.scan_done(result);
    const auto problems = catalog.problems();

    REQUIRE(problems.size() == PluginCatalog::max_problem_lines);
    CHECK(problems[0] == "The program x was not found.");
    CHECK(problems.back().find("17 more") != std::string::npos);
}

TEST_CASE("The files the scan disabled, and what the scan did, are kept for the plugins page",
          "[app][plugins][PLG-2][PLG-3]")
{
    PluginCatalog catalog;
    CHECK(catalog.disabled_files().empty());
    CHECK(catalog.last_scan().files_found == 0);

    PluginScanResult result;
    result.report.files_found = 4;
    result.report.files_scanned = 3;
    result.report.files_cached = 1;
    result.report.failures.push_back({"/p/bad.clap", ScanFailureKind::load_failed, "not a plugin"});
    result.report.failures.push_back({"/p/crashy.clap", ScanFailureKind::crashed, "crashed"});
    result.report.disabled.push_back({"/p/crashy.clap", ScanFailureKind::crashed, "crashed"});
    catalog.scan_done(result);

    REQUIRE(catalog.disabled_files().size() == 1);
    CHECK(catalog.disabled_files()[0].file == std::filesystem::path("/p/crashy.clap"));
    CHECK(catalog.last_scan().files_found == 4);
    CHECK(catalog.last_scan().files_scanned == 3);
    CHECK(catalog.last_scan().files_cached == 1);
    CHECK(catalog.last_scan().files_failed == 2);
    CHECK_FALSE(catalog.last_scan().cancelled);

    // The next scan replaces them.
    catalog.scan_done(PluginScanResult{});
    CHECK(catalog.disabled_files().empty());
}
