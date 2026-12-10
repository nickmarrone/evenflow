// SPDX-License-Identifier: AGPL-3.0-or-later

// A tiny host in its own process, so tests can watch a test plugin crash it and
// read what the plugin recorded across the process boundary (TEST-5).
//
//     evenflow_test_plugin_probe <clap|vst3> <plugin bundle> <scenario> [null-write]
//
// Scenarios (each runs one process call of 64 samples):
//     quiet        a harmless note and a harmless Crash value
//     crash-note   note-on of the crash key
//     crash-param  the Crash parameter raised to 1
// A crash plugin crashes by aborting; with the extra argument `null-write` it
// has first been told to crash by writing through a null pointer instead. The
// probe exits 0 if the plugin survived, 2 on a usage error, 3 if it cannot load
// the plugin.

#include "common/plugin_spec.hpp"
#include "host/clap_host.hpp"
#include "host/plugin_paths.hpp"
#include "host/vst3_host.hpp"

#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>

#ifdef _WIN32
#include <cstdlib>
#include <crtdbg.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#endif
#ifdef __linux__
#include <sys/prctl.h>
#endif

using namespace evenflow::test_plugins;

namespace {

struct Scenario
{
    bool note_on_crash_key = false;
    bool crash_value_raised = false;
    bool null_write = false;
};

int run_clap(const std::filesystem::path& bundle, const Scenario& scenario)
{
    ClapPlugin plugin(clap_binary(bundle));
    plugin.start(48000.0, 64);
    std::vector<ClapEvent> events;
    if (scenario.null_write) {
        events.push_back(clap_param_value(0, param_crash_mode, 1.0));
    }
    events.push_back(clap_note_on(2, 1, scenario.note_on_crash_key ? crash_note_key : 60, 1.0));
    events.push_back(clap_param_value(4, param_crash, scenario.crash_value_raised ? 1.0 : 0.0));
    plugin.process(64, events);
    return 0;
}

int run_vst3(const std::filesystem::path& bundle, const Scenario& scenario)
{
    Vst3Plugin plugin(bundle);
    plugin.start(48000.0, 64);
    std::vector<Vst3ParamPoint> changes;
    if (scenario.null_write) {
        changes.push_back({param_crash_mode, 0, 1.0});
    }
    changes.push_back({param_crash, 4, scenario.crash_value_raised ? 1.0 : 0.0});
    plugin.process(64,
                   {vst3_note_on(2, 1, 0, scenario.note_on_crash_key ? crash_note_key : 60, 1.0f)},
                   changes);
    return 0;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 4) {
        std::fprintf(stderr, "usage: %s <clap|vst3> <bundle> <quiet|crash-note|crash-param> [null-write]\n",
                     argv[0]);
        return 2;
    }
#ifdef _WIN32
    // Crashing is the point, so never stop on a dialog: no "abort() has been
    // called" box from the debug runtime and no Windows Error Reporting.
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_DEBUG);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_DEBUG);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#else
    // Crashing is the point, so don't leave core dumps behind or wait for a crash handler.
    const rlimit no_core{0, 0};
    setrlimit(RLIMIT_CORE, &no_core);
#endif
#ifdef __linux__
    // A crash-reporting core_pattern ignores the limit above; this stops it.
    prctl(PR_SET_DUMPABLE, 0);
#endif
    const std::string format = argv[1];
    const std::string scenario_name = argv[3];
    Scenario scenario;
    scenario.note_on_crash_key = scenario_name == "crash-note";
    scenario.crash_value_raised = scenario_name == "crash-param";
    scenario.null_write = argc > 4 && std::strcmp(argv[4], "null-write") == 0;
    if ((format != "clap" && format != "vst3") ||
        (scenario_name != "quiet" && !scenario.note_on_crash_key && !scenario.crash_value_raised)) {
        std::fprintf(stderr, "unknown format or scenario\n");
        return 2;
    }

    try {
        return format == "clap" ? run_clap(argv[2], scenario) : run_vst3(argv[2], scenario);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 3;
    }
}
