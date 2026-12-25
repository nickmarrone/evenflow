# Evenflow

A digital audio workstation for composing, performing and recording, with deep modulation and first-class eurorack and MIDI integration. Written in C++20; Linux first, with Windows and macOS following.

Evenflow is at an early stage: it plays audio and MIDI clips from a Grid and a Timeline, records audio and MIDI, and has a mixer, plugins, effects, automation, and CV modules that are patched with cables. The [manual](docs/manual/README.md) goes from building it to a playing, saved Project, and describes everything it can do so far.

![Evenflow playing a Scene](docs/manual/pictures/window-song.png)

For how it is designed, see the [behaviour spec](docs/spec/README.md), the [roadmap](docs/spec/roadmap.md), the [design decisions](docs/adr/) and the [glossary](GLOSSARY.md).

## Build and run

This builds the release version, the one for making music; a debug build is many times slower. You need Git, CMake 3.25 or newer, Ninja and a C++20 compiler (CI uses GCC 14; GCC 15 and Clang 21 also work). On Linux you also need some development packages; [Getting started](docs/manual/getting-started.md) has the command that installs them all on Debian and Ubuntu.

```sh
git clone --recursive https://github.com/nickmarrone/evenflow.git
cd evenflow
cmake --preset release
cmake --build --preset release --target evenflow_app
```

If your distribution's standard compiler is older than GCC 14 (`g++ --version`), name a newer one when configuring: `cmake --preset release -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14`.

The build takes some minutes and several gigabytes of memory; add `-j4` to `cmake --build …` if the computer runs out. To update later, run `git pull`, `git submodule update --init --recursive` and the same `cmake --build …` again.

On Linux, Evenflow is a JACK client, and plays through ALSA where there is no JACK server. Under PipeWire, start it through PipeWire's JACK library:

```sh
pw-jack build/release/app/evenflow_app_artefacts/Release/Evenflow
```

Leave out `pw-jack` if your distribution already makes that library the default, or if you don't use PipeWire.

It appears in the audio graph as `Evenflow`. Connect its ports `Main L` and `Main R` to your speakers, with a patchbay such as qpwgraph: it does not do that by itself. [Getting started](docs/manual/getting-started.md) goes on from here to a first clip.

## Develop and test

```sh
cmake --workflow --preset debug
```

This configures, builds and runs every test in `build/debug/`. To rebuild and test after a change: `cmake --build --preset debug && ctest --preset debug`. The debug app is `build/debug/app/evenflow_app_artefacts/Debug/Evenflow`.

`cmake --workflow --preset release` does the same for the release build. The sanitizer builds are `asan` (AddressSanitizer), `ubsan` (UndefinedBehaviorSanitizer), `tsan` (ThreadSanitizer) and `rtsan` (RealtimeSanitizer, which needs clang 20 or newer), for example `cmake --workflow --preset asan`. CI runs all four on every push. See [AGENTS.md](AGENTS.md#sanitizers) for what each checks and how to mark real-time code.

## Licence

Evenflow is free software under the [GNU Affero General Public License v3](LICENSE) ([why](docs/adr/0001-license-agplv3.md)).

Third-party code and its licences: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
