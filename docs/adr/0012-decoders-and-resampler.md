# Decoders are dr_flac, dr_mp3 and stb_vorbis; sample-rate conversion is libsamplerate

The engine cannot use JUCE (ADR 0004), so it needs its own decoders and resampler (AUD-1, AUD-5). We read WAV and AIFF ourselves, and take:

- **dr_flac** and **dr_mp3** from dr_libs (single headers, public domain or MIT-0) for FLAC and MP3;
- **stb_vorbis** from stb (single file, public domain or MIT) for Ogg Vorbis;
- **libsamplerate** 0.2.2 (BSD-2-Clause) for sample-rate conversion, always at its best sinc quality, which is the "high-quality interpolation" AUD-5 asks for.

All are compatible with the AGPLv3, build with plain C or C++ on Linux, Windows (MSVC) and macOS, have no dependencies of their own and add no system packages. Each is a submodule pinned to an exact commit (a release tag where one exists; dr_libs and stb have none).

Decoders read an untrusted file, so they only ever run off the audio thread, and a decode failure is an error for the user, never a crash we can avoid.

libsamplerate lets the ratio of the rates change from sample to sample, so it works out every weight of its filter again for every output: a third of a second for each 8-second loop, 43 seconds for a Project of PERF-3's size. Our ratios are fixed, and between the usual rates the weights repeat after at most a few hundred outputs. So we pass impulses through libsamplerate once for each pair of rates, keep the weights that come out, and apply those in a vectorised loop of our own (`engine/src/resample.cpp`). The filter stays libsamplerate's: the results agree to better than -120 dB, which a test checks for ten pairs of rates. Between odd rates, such as 44,099 and 48,000 Hz, the audio still goes through libsamplerate itself.

## Rejected

- **Rubber Band's resampler.** We already ship Rubber Band, but its resampler is internal, not part of the public API, so using it would mean including its private headers and tracking its changes.
- **libsndfile** (LGPL-2.1+) with libFLAC, libogg, libvorbis, mpg123 and LAME. One API, but it needs five more submodules, several of them with their own build systems and feature checks on Windows and macOS.
- **minimp3** (CC0). Small, but dr_mp3 is the same decoder with a ready file and PCM-frame API.
- **libvorbis and libogg** (BSD-3-Clause). More thoroughly maintained than stb_vorbis, but two libraries with their own CMake for one format. stb_vorbis can be swapped for them later behind `read_audio_file`, which is the only caller.
- **Our own resampler.** A windowed-sinc filter is easy to write and hard to get right (aliasing, ratios that are not rational, tuning); not worth owning.
- **miniaudio.** Decoding, resampling and device I/O in one file, but the device half duplicates what the app does.
