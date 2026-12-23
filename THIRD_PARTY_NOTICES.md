# Third-party notices

Evenflow itself is under the [GNU Affero General Public License v3](LICENSE) or later. It builds on the software below, each a git submodule under `third_party/` pinned to the exact commit shown. Each one's full licence text is in its own directory.

| Dependency | Version | Commit | Licence | Used for |
| --- | --- | --- | --- | --- |
| [JUCE](https://github.com/juce-framework/JUCE) (`third_party/JUCE`) | 9.0.7 | `ae9ad0d7bc5f7a96d11c69b23c1560132aadb99a` | AGPL-3.0 (JUCE is dual-licensed; we use it under the AGPLv3 option) | The app only: audio device I/O, audio files, GUI ([ADR 0004](docs/adr/0004-cpp-juce-with-independent-engine.md)). Never the engine. |
| [VST3 SDK](https://github.com/steinbergmedia/vst3sdk) (`third_party/vst3sdk/pluginterfaces`, `third_party/vst3sdk/base`, `third_party/vst3sdk/public.sdk`) | 3.8.1 (build 84) | `4f547e8e102b47de4a8b8aaf343c73b700786372` (pluginterfaces), `fcf9da0bd27a16f7f03773a3a39822f28f5c8477` (base), `586dc5e6c8012c3e4b01c79389375cbe96bdb1da` (public.sdk) | MIT | Hosting VST3 plugins in the Sandbox ([ADR 0005](docs/adr/0005-plugins-in-sandboxes-hosted-directly.md)). We take only these three components, not the SDK's GUI, samples or tutorials. |
| [CLAP](https://github.com/free-audio/clap) (`third_party/clap`) | 1.2.11 | `e0657772aac32bb40ab383d9bc2e342ee77aab6a` | MIT | Hosting CLAP plugins in the Sandbox (ADR 0005). Headers only. |
| [Rubber Band](https://github.com/breakfastquay/rubberband) (`third_party/rubberband`) | 4.0.0 | `1d95888bec3ae0a17c0c4af791810d5a63f6bc35` | GPL-2.0-or-later (Rubber Band also has a separate commercial licence, which we do not use) | The high-quality Stretch mode ([ADR 0009](docs/adr/0009-stretch-behind-one-interface.md)). Built as its single compilation unit, from a copy with changes of our own for speed and for the audio thread ([ADR 0015](docs/adr/0015-changed-copy-of-rubber-band.md)): `cmake/rubberband/` and `cmake/ThirdParty.cmake` hold them, and what is made from Rubber Band's files stays under its licence. |
| [dr_libs](https://github.com/mackron/dr_libs) (`third_party/dr_libs`) | no release tags (November 2026) | `dfbebc36e7a17a0f9511798c1bd77d96f0e74413` | Public domain (Unlicense) or MIT-0, our choice | Decoding FLAC (`dr_flac.h`) and MP3 (`dr_mp3.h`) in the engine ([ADR 0012](docs/adr/0012-decoders-and-resampler.md)). Single headers. |
| [stb](https://github.com/nothings/stb) (`third_party/stb`) | no release tags (stb_vorbis 1.25) | `6b5799bae8a1fe3792691ef4b72ae26434c3e799` | Public domain (Unlicense) or MIT, our choice | Decoding Ogg Vorbis (`stb_vorbis.c`) in the engine (ADR 0012). We use that one file. |
| [libsamplerate](https://github.com/libsndfile/libsamplerate) (`third_party/libsamplerate`) | 0.2.2 | `c96f5e3de9c4488f4e6c97f59f5245f22fda22f7` | BSD-2-Clause | High-quality sample-rate conversion in the engine (ADR 0012). |
| [IBM Plex Sans Condensed](https://github.com/google/fonts/tree/main/ofl/ibmplexsanscondensed) (`app/fonts`) | as in `google/fonts`, December 2026 | our copy, unchanged | OFL-1.1, Reserved Font Name "Plex" ([its text](app/fonts/IBMPlexSansCondensed-OFL.txt)) | The typeface of the window (UI-60), within the app. |
| [Catch2](https://github.com/catchorg/Catch2) (`third_party/Catch2`) | 3.16.1 | `08092139210881f01a34e60c5f2fd6afa0ea4024` | BSL-1.0 | Unit tests only; not shipped. |

Rubber Band's GPL-2.0-or-later and the AGPLv3 are compatible when the combined work is distributed under the AGPLv3 (as GPL-3.0-or-later terms), which is what Evenflow does.

When you update a submodule, change its row here in the same commit.
