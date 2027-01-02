// SPDX-License-Identifier: AGPL-3.0-or-later

// Runs the benchmarks and says which targets they meet:
//
//     evenflow-benchmarks [--brief] [name...]
//     evenflow-benchmarks [--brief] --write <new folder>
//
// Without names it runs them all. Returns 1 if a target is missed, unless
// --brief, which only sees that the benchmarks work. --write saves the Projects of two of them
// instead, for with_window.py.

#include "benchmark.hpp"
#include "projects.hpp"

#include <algorithm>
#include <exception>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace evenflow::benchmark;

struct Benchmark {
    const char* name;
    const char* requirement;
    Result (*run)(const Options& options, JobProgress& progress);
};

constexpr Benchmark benchmarks[] = {
    {"stretched-tracks", "PERF-1", stretched_tracks},
    {"fourier-transform", "PERF-1", fourier_transform},
    {"lfo-destinations", "PERF-2", lfo_destinations},
    {"open-project", "PERF-3", open_project},
    {"grouped-mix", "PERF-4", grouped_mix},
    {"voice-modulators", "PERF-5", voice_modulators},
    {"effects", "PERF-6", effects},
    {"timeline-song", "PERF-8", timeline_song},
    {"timeline-loop", "PERF-9", timeline_loop},
    {"timeline-locate", "PERF-9", timeline_locate},
    {"timeline-edits", "PERF-10", timeline_edits},
    {"timeline-export", "PERF-11", timeline_export},
    {"open-timeline", "PERF-13", open_timeline},
    {"recorded-inputs", "PERF-14", recorded_inputs},
    {"from-the-disk", "PERF-15", from_the_disk},
    {"sound-in-memory", "PERF-16", sound_in_memory},
    {"found-transients", "PERF-17", found_transients},
    {"slices", "PERF-18", slices},
    {"cv-modules", "PERF-20", cv_modules},
    {"controller-mappings", "PERF-21", controller_mappings},
    {"later-effects", "PERF-22", later_effects},
    {"expressive-notes", "PERF-23", expressive_notes},
    {"freezing", "PERF-24", freezing},
    {"browser-list", "PERF-25", browser_list},
    {"classic-filter", "PERF-27", classic_filter},
};

int usage(std::ostream& out)
{
    out << "usage: evenflow-benchmarks [--brief] [name...]\nbenchmarks:";
    for (const Benchmark& benchmark : benchmarks) {
        out << ' ' << benchmark.name;
    }
    out << '\n';
    return 2;
}

int run(const std::vector<std::string_view>& arguments)
{
    Options options{.brief = false, .folder = EVENFLOW_BENCHMARK_FOLDER};
    std::vector<Benchmark> chosen;
    for (std::size_t n = 0; n < arguments.size(); ++n) {
        const std::string_view argument = arguments[n];
        if (argument == "--write") {
            if (n + 2 != arguments.size()) {
                return usage(std::cerr);
            }
            JobProgress progress({"write"}, false);
            write_projects(arguments[n + 1], options, progress);
            return 0;
        }
        if (argument == "--brief") {
            options.brief = true;
            continue;
        }
        const auto* const found =
            std::ranges::find_if(benchmarks, [&](const Benchmark& b) { return argument == b.name; });
        if (found == std::end(benchmarks)) {
            return usage(std::cerr);
        }
        chosen.push_back(*found);
    }
    if (chosen.empty()) {
        chosen.assign(std::begin(benchmarks), std::end(benchmarks));
    }
    if (std::string_view(EVENFLOW_BENCHMARK_BUILD) != "Release") {
        std::cout << "This is a " EVENFLOW_BENCHMARK_BUILD
                     " build: the targets are for a Release build.\n";
    }

    std::vector<std::string> names;
    for (const Benchmark& benchmark : chosen) {
        names.emplace_back(benchmark.name);
    }
    JobProgress progress(names, !options.brief);
    std::string missed;
    try {
        for (const Benchmark& benchmark : chosen) {
            const Result result = benchmark.run(options, progress);
            progress.next();
            const char* const verdict = options.brief ? "RAN " : result.passed ? "PASS" : "FAIL";
            std::cout << verdict << ' ' << benchmark.requirement << ' ' << benchmark.name << ": "
                      << result.measured << std::endl;
            if (!result.passed) {
                missed += (missed.empty() ? "" : ", ") + std::string(benchmark.requirement);
            }
        }
    } catch (const std::exception& error) {
        progress.finish(false, error.what());
        throw;
    }
    if (options.brief) {
        progress.finish(true, "brief: nothing judged");
        return 0;
    }
    progress.finish(missed.empty(), missed.empty() ? "every target met" : "missed " + missed);
    return missed.empty() ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    try {
        return run({argv + 1, argv + argc});
    } catch (const std::exception& error) {
        std::cerr << "evenflow-benchmarks: " << error.what() << '\n';
        return 3;
    }
}
