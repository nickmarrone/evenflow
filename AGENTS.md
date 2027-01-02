# Evenflow: notes for coding agents

Evenflow is a C++20 digital audio workstation (AGPLv3). Read [GLOSSARY.md](GLOSSARY.md) before naming anything, and the spec file for your ticket's requirement ids under [docs/spec/](docs/spec/README.md).

## Build and test

```sh
git submodule update --init --recursive   # once per clone
cmake --workflow --preset debug           # configure, build, run all tests
cmake --build --preset debug && ctest --preset debug   # iterate
ctest --preset debug -L PLAT-2            # tests covering one requirement
pw-jack ctest --preset debug -L jack      # JACK client tests, through PipeWire's libjack
```

Tests that need a JACK server skip without one (as in CI); under PipeWire, run them through `pw-jack` as above.

On Linux the tests of plugin editors (PLG-30) open their windows in an Xvfb of their own (package `xvfb`), never in your session, and skip without one. Set `EVENFLOW_XVFB` to use one that is not on the `PATH`.

`ctest --preset debug -j4 -L vcv` runs the VCV Rack tests (TEST-3, Linux, local only): a private PipeWire daemon with a dummy driver (never your session or hardware), a headless Rack with a temporary user folder, and the app's JACK client. They skip where Rack, `pipewire` or `pw-jack` is missing. Rack is found through `EVENFLOW_RACK_DIR`, the CMake option `EVENFLOW_VCV_RACK_DIR`, or `~/bin/Rack2Free`. The harness and its fixed patches are in `tests/vcv/`; acceptance scenarios 5 and 6 are in `tests/vcv/vcv_scenarios_test.cpp`.

`ctest --preset debug -L ui` runs the tests of the window (Linux): they start the app on a desktop of its own (Xvfb) and work it with a mouse and a keyboard, without a screen. They skip where Xvfb, libXtst or, for sound, PipeWire is missing. [docs/testing-the-window.md](docs/testing-the-window.md) says how to write one, and how to work the app from a script and take its picture. A new button, menu item, dialog or shortcut needs a test and a row in `tests/ui/controls.md`, which a test holds to the sources.

Presets: `debug`, `release` and the sanitizer presets below. Builds go to `build/<preset>/`. CI (`.github/workflows/ci.yml`) runs the `release` workflow on Linux (GCC 14), Windows (MSVC) and macOS (Apple clang); `.github/workflows/sanitizers.yml` runs every sanitizer preset on Linux, without the tests of the window. Every night, on `main`, they run what would hold a pull request up: the `debug` workflow on Windows and macOS, and the tests of the window under each sanitizer. What the night finds is put right in the next pull request. Run every test locally once for each pull request. Both compile through ccache. A change to documents alone (`docs/`, `*.md` but not `tests/ui/controls.md`) runs neither, only `.github/workflows/documents.yml`, which checks the coverage lists and the notices. Keep both green. Windows and macOS can only be checked in CI.

## Benchmarks

```sh
cmake --build --preset release --target evenflow_benchmarks
build/release/benchmarks/evenflow-benchmarks                    # all of them, about 40 minutes and 20 GB of the disk meanwhile
build/release/benchmarks/evenflow-benchmarks stretched-tracks   # one by name
benchmarks/against_milestone.py 1                               # PERF-7: builds milestone 1's engine too, and compares; 2 for PERF-12, 3 for PERF-19, 4 for PERF-26
benchmarks/with_window.py                                      # TEST-12: plays two of them in the app, with its window open
```

Each prints PASS or FAIL against its target, and the program returns 1 when one is missed. Run them from a Release build on an otherwise idle machine. For PERF-4, which loads the development machine to 90 %, that means without a browser or a coding agent open: a tenth of a second of their work makes late blocks. A run shows its progress in the job-progress pane (`~/.claude/progress/`) where there is one. CTest's `benchmarks.run` runs short versions that judge nothing.

## Sanitizers

Each sanitizer is a Debug build of everything, compiled with `-O2`, run with the same tests (`cmake --workflow --preset <name>`; or `cmake --preset <name>`, then `cmake --build --preset <name> && ctest --preset <name>`):

| Preset | Sanitizer | Notes |
| --- | --- | --- |
| `asan` | AddressSanitizer | memory errors and leaks |
| `ubsan` | UndefinedBehaviorSanitizer | any finding fails the run |
| `tsan` | ThreadSanitizer | data races |
| `rtsan` | RealtimeSanitizer | clang 20 or newer; the preset sets `CC=clang` and `CXX=clang++` |

`rtsan` checks RT-1. Mark every function that runs on the audio thread with `EVENFLOW_REALTIME` from `<evenflow/engine/realtime.hpp>`, after `noexcept` on the declaration and the definition: `void process(Buffer&) noexcept EVENFLOW_REALTIME;`. An allocation, lock, wait or I/O call reached from a marked function then aborts the test with a report. The macro expands to nothing on compilers without `[[clang::nonblocking]]`. The `rtsan` preset also builds `realtime.detects-allocation`, which must see RealtimeSanitizer stop a deliberate allocation, so the job cannot pass with the checking off.

## Layout

- `engine/`: the `evenflow::engine` library: everything that makes sound. Public headers in `engine/include/evenflow/engine/`. It never depends on JUCE ([ADR 0004](docs/adr/0004-cpp-juce-with-independent-engine.md)); the CTest `engine.without-juce` fails if it links or includes JUCE.
- `engine/kernels/`: the `evenflow::kernels` library: vectorised loops over spectra, called by the copy of Rubber Band that we build ([ADR 0015](docs/adr/0015-changed-copy-of-rubber-band.md)). It depends on nothing. Our versions of Rubber Band's files are in `cmake/rubberband/`; after an update of Rubber Band, configuring says which of them to bring up to date.
- `app/`: the application. The only place JUCE may be used. `app/jack/` is the JACK client (`evenflow::app_jack`, Linux): it talks to libjack directly ([ADR 0011](docs/adr/0011-jack-through-libjack.md)) and stays JUCE-free so the test runner can link it.
- `app/crash/`: writes a report when the app crashes (`evenflow::app_crash`, Linux, JUCE-free). In the handler only async-signal-safe calls: [docs/crash-reports.md](docs/crash-reports.md).
- `tests/`: one Catch2 runner, `evenflow_tests`. Mirror the source tree (`tests/engine/...`) and list each new file in `tests/CMakeLists.txt`.
- `benchmarks/`: `evenflow-benchmarks`, which measures the performance targets (PERF-1 to PERF-26).
- `tests/test_plugins/`: test-only CLAP and VST3 plugins (recorder instrument, recorder effect, latent effect, instrument with several outputs, crash-on-command), written against the CLAP headers and VST3 SDK and built only with the tests, plus the glue that loads them. A plugin writes what it receives to the file named by `EVENFLOW_TEST_PLUGIN_LOG`; the format is documented in `tests/test_plugins/common/recorder_log.hpp`. Plugin tests carry the tags `[test_plugins]` and `[TEST-5]`.
- `third_party/`: git submodules, each pinned to an exact commit (a release tag where one exists). Add them with `add_subdirectory(... SYSTEM EXCLUDE_FROM_ALL)`; our warnings never apply to them. Record each one's pinned version and licence in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) (the CTest `third-party.notices` fails if a submodule is missing there); wire it up in `cmake/ThirdParty.cmake`.
- `cmake/`: our CMake helpers. `docs/adr/`: decisions. `docs/spec/`: the behaviour spec. `docs/bug-reports/`: faults of other projects that we found, written up for them.

## Code conventions

- Call `evenflow_target_defaults(<target>)` on every target we own: strict warnings, and warnings are errors. Fix the code that warns.
- Namespace `evenflow::engine` for engine code. Files `snake_case.hpp` / `.cpp` with `#pragma once`; types `PascalCase`; functions and variables `snake_case`; private members `snake_case_`. Start each source file with `// SPDX-License-Identifier: AGPL-3.0-or-later`.
- Name things with the glossary's terms (Main, Slot, Stretch, Base Value).

## Tests

Work test-first: write the failing test, watch it fail, then make it pass. Tag each `TEST_CASE` with the requirement ids it covers and its area, e.g. `[engine][RT-1]`; tags become CTest labels. Two more say how CTest runs a test: `[serial]` for one that judges time and has to run alone, `[sound]` for one of the window with a sound server of its own, which takes two processors. Use `[serial]` only where a wait on the result will not do: each one holds up all the others. [docs/spec/m1/coverage.md](docs/spec/m1/coverage.md) and [docs/spec/m2/coverage.md](docs/spec/m2/coverage.md) name what checks each requirement, as does [docs/spec/look/coverage.md](docs/spec/look/coverage.md) for the new look and [docs/spec/m3/coverage.md](docs/spec/m3/coverage.md) for milestone 3 and [docs/spec/m4/coverage.md](docs/spec/m4/coverage.md) for milestone 4 and [docs/spec/m5/coverage.md](docs/spec/m5/coverage.md) for milestone 5; the CTests `spec.coverage.m1`, `spec.coverage.m2`, `spec.coverage.look`, `spec.coverage.m3`, `spec.coverage.m4` and `spec.coverage.m5` fail if one has no row there, or if a file it names no longer has a test with that tag. Engine tests run without a window or audio device.

## Cleanroom

Implement only from `docs/spec/` and `docs/adr/`, in our own words and with our own names ([ADR 0002](docs/adr/0002-cleanroom-from-own-spec.md)). `vendor/` holds the reference product's manual and is off limits: never open it, and never use the reference product's names for features, devices, views or file formats. When the spec is silent or unclear, ask or propose a spec change.

## Real-time rules

Code that runs on the audio thread never allocates or frees memory, takes a lock, waits on another thread, performs I/O, or calls anything that might (RT-1). Edits reach the audio thread only as a newly compiled, immutable render graph swapped in atomically ([ADR 0007](docs/adr/0007-one-process-immutable-render-graph.md), RT-2). Preallocate on the UI thread; hand data across with lock-free queues.

## Decisions

Add an ADR in `docs/adr/` (next number, one short page, see the existing ones) only for a choice that is hard to reverse, surprising without context, and made between real alternatives.

## Commits and branches

- One branch per ticket, `ticket-NN-short-name` (e.g. `ticket-02-build-skeleton`), from `main`; merge through a pull request with green CI.
- Small logical commits, each building and passing tests. Subject: an imperative sentence in sentence case, no prefix or trailing period ("Add the tick time base"); a body says why when that is not obvious.
- Never force-push a shared branch or commit to `main` directly.
