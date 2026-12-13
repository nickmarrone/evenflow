# Evenflow

A digital audio workstation for composing, performing and recording, with deep modulation and first-class eurorack and MIDI integration. Written in C++20; Linux first, with Windows and macOS following.

Evenflow is at an early stage: milestone 1 ("first sound from the Grid") is being built. See the [behaviour spec](docs/spec/README.md), the [roadmap](docs/spec/roadmap.md), the [design decisions](docs/adr/) and the [glossary](GLOSSARY.md).

## Build and test

You need CMake 3.25 or newer, Ninja and a C++20 compiler (CI uses GCC 14; GCC 15 and Clang 21 also work).

```sh
git clone --recursive https://github.com/nickmarrone/evenflow.git
cd evenflow
cmake --workflow --preset debug
```

The last command configures, builds and runs every test in `build/debug/`. Other presets: `release`, and the sanitizer builds `asan` (AddressSanitizer), `ubsan` (UndefinedBehaviorSanitizer), `tsan` (ThreadSanitizer) and `rtsan` (RealtimeSanitizer, which needs clang 20 or newer). On Linux, configuring builds JUCE's helper tool, which needs the FreeType and Fontconfig development packages (Debian and Ubuntu: `libfreetype-dev libfontconfig1-dev`; the app needs more, see the CI workflow, including the JACK headers: `libjack-jackd2-dev`). In an existing clone without submodules, run `git submodule update --init --recursive` first.

To rebuild and test after a change: `cmake --build --preset debug && ctest --preset debug`.

To run the tests under a sanitizer, use its preset the same way, for example `cmake --workflow --preset asan` or `cmake --workflow --preset rtsan`. CI runs all four on every push. See [AGENTS.md](AGENTS.md#sanitizers) for what each checks and how to mark real-time code.

## Run

On Linux, Evenflow is a JACK client. Under PipeWire, start it through PipeWire's JACK library unless your distribution already makes that the default:

```sh
pw-jack build/debug/app/evenflow_app_artefacts/Debug/Evenflow
```

It appears in the audio graph as `Evenflow`, with ports `Main L` and `Main R`. With no JACK server it opens without audio.

The window shows the Grid with one Audio Track. Click an empty Slot (or drop a file on one) to import a WAV, AIFF, FLAC, Ogg Vorbis or MP3 file into it, click a filled Slot's triangle to launch its clip, and use the Stop button under the track to stop it. Right-click the Grid to add tracks and Scenes, and anything in it for what can be done to it. **Settings...** has the outputs, the MIDI ports and the plugins. File > Save As (Ctrl+Shift+S) saves the Project as a new folder, Save (Ctrl+S) saves it again, and Open (Ctrl+O) opens a Project folder.

## Licence

Evenflow is free software under the [GNU Affero General Public License v3](LICENSE) ([why](docs/adr/0001-license-agplv3.md)).

Third-party code and its licences: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
