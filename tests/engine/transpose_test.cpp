// SPDX-License-Identifier: AGPL-3.0-or-later

// Transpose, detune and formant preservation of a clip in High quality
// (AUD-30, AUD-43). The pitch heard is measured objectively, from the upward
// zero crossings of a long steady stretch of the rendered sine.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <stdexcept>
#include <vector>

using evenflow::engine::AudioClip;
using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::StretchMode;
using evenflow::engine::Tempo;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

using Samples = std::vector<float>;

constexpr std::uint32_t rate = 48000;
// Four bars of 4/4 at 120 BPM: eight seconds, which the clip is fitted to.
constexpr std::size_t clip_frames = 4 * 96'000;

Samples sine(double frequency, std::size_t frames)
{
    Samples samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(
            0.5 * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(n)
                           / static_cast<double>(rate)));
    }
    return samples;
}

// A 110 Hz tone whose harmonics are loudest around 1 kHz, as if sung through
// one resonance: its formant.
Samples voiced(std::size_t frames)
{
    Samples samples(frames);
    for (int harmonic = 1; harmonic * 110.0 < 4000.0; ++harmonic) {
        const double frequency = harmonic * 110.0;
        const double level = 0.12 * std::exp(-std::pow((frequency - 1000.0) / 300.0, 2.0));
        for (std::size_t n = 0; n < frames; ++n) {
            samples[n] += static_cast<float>(
                level * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(n)
                                 / static_cast<double>(rate)));
        }
    }
    return samples;
}

// The amplitude of `samples` at `frequency` over [from, to) (Goertzel).
double level_at(const Samples& samples, double frequency, std::size_t from, std::size_t to)
{
    const double step = 2.0 * std::numbers::pi * frequency / static_cast<double>(rate);
    double re = 0.0;
    double im = 0.0;
    for (std::size_t n = from; n < to; ++n) {
        re += static_cast<double>(samples[n]) * std::cos(step * static_cast<double>(n));
        im -= static_cast<double>(samples[n]) * std::sin(step * static_cast<double>(n));
    }
    return 2.0 * std::hypot(re, im) / static_cast<double>(to - from);
}

// The frequency of `samples` over [from, to), in Hz, from the first and last
// upward zero crossing there, each placed by linear interpolation.
double measured_hz(const Samples& samples, std::size_t from, std::size_t to)
{
    double first = 0.0;
    double last = 0.0;
    int crossings = 0;
    for (std::size_t n = from + 1; n < to; ++n) {
        if (samples[n - 1] < 0.0f && samples[n] >= 0.0f) {
            const double at = static_cast<double>(n - 1)
                              + static_cast<double>(-samples[n - 1])
                                    / static_cast<double>(samples[n] - samples[n - 1]);
            if (crossings++ == 0) {
                first = at;
            }
            last = at;
        }
    }
    REQUIRE(crossings > 10);
    return static_cast<double>(crossings - 1) * rate / (last - first);
}

double cents_between(double heard, double expected)
{
    return 1200.0 * std::log2(heard / expected);
}

// One Audio Track holding four bars of a 440 Hz sine at 120 BPM, fitted (so
// stretched and looping) and in High quality, playing at 120 BPM: at the
// clip's own speed.
struct Transposed {
    static constexpr double source_hz = 440.0;

    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = evenflow::test::add_unity_track(project, "Audio 1");
    ClipId clip{};
    Engine engine;
    OfflineRenderer renderer;
    Samples heard;

    explicit Transposed(const Samples& source = sine(source_hz, clip_frames))
        : renderer(engine, AudioFormat{.sample_rate = rate,
                                       .max_block_frames = 512,
                                       .output_channels = 2})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto file = sources.write("tone.wav", float_wav_file(rate, {source}));
        clip = project.import_audio_clip(track, 0, file, true).id;
        project.set_clip_stretch_mode(project.clip_at(track, 0), StretchMode::high_quality);
        engine.transport().set_tempo(Tempo::from_bpm(120.0));
        engine.update(project);
    }

    void edited() { engine.update(project); }

    void take(std::size_t frames)
    {
        const auto part = renderer.render(frames);
        heard.insert(heard.end(), part[0].begin(), part[0].end());
    }

    // Plays the clip from its start and measures 2 s of its steady sound,
    // after a second to settle.
    double measure()
    {
        REQUIRE(engine.launch_clip(track, clip));
        take(4 * rate);
        return measured_hz(heard, 2 * rate, 4 * rate);
    }
};

} // namespace

TEST_CASE("A transposed clip sounds at the transposed frequency, within a cent",
          "[engine][AUD-30][AUD-43]")
{
    const int semitones = GENERATE(-24, -12, -7, -1, 1, 5, 12, 24, 36, 48);
    Transposed grid;
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), semitones);
    grid.edited();
    const double expected = Transposed::source_hz * std::pow(2.0, semitones / 12.0);
    const double heard = grid.measure();
    INFO(semitones << " semitones: expected " << expected << " Hz, heard " << heard << " Hz");
    CHECK(std::abs(cents_between(heard, expected)) < 1.0);
}

TEST_CASE("Detune moves the pitch by cents, alone or with a transposition",
          "[engine][AUD-30][AUD-43]")
{
    struct Case {
        int semitones;
        double cents;
    };
    const Case pitch = GENERATE(Case{0, 50.0}, Case{0, -50.0}, Case{0, 12.5}, Case{7, -33.0},
                                Case{-19, 49.0});
    Transposed grid;
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), pitch.semitones);
    grid.project.set_clip_detune_cents(grid.project.clip_at(grid.track, 0), pitch.cents);
    grid.edited();
    const double expected =
        Transposed::source_hz * std::pow(2.0, (pitch.semitones + pitch.cents / 100.0) / 12.0);
    const double heard = grid.measure();
    INFO(pitch.semitones << " semitones and " << pitch.cents << " cents: expected " << expected
                         << " Hz, heard " << heard << " Hz");
    CHECK(std::abs(cents_between(heard, expected)) < 1.0);
}

TEST_CASE("A transposed clip keeps its tempo: pitch and time are independent",
          "[engine][AUD-30][AUD-43]")
{
    Transposed grid;
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), 7);
    grid.edited();
    grid.engine.transport().set_tempo(Tempo::from_bpm(90.0)); // stretched by 4/3
    const double expected = Transposed::source_hz * std::pow(2.0, 7.0 / 12.0);
    CHECK(std::abs(cents_between(grid.measure(), expected)) < 1.0);
}

TEST_CASE("Preserving formants leaves the transposed pitch where it was",
          "[engine][AUD-30][AUD-43]")
{
    Transposed grid;
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), 5);
    grid.project.set_clip_preserve_formants(grid.project.clip_at(grid.track, 0), true);
    grid.edited();
    const double expected = Transposed::source_hz * std::pow(2.0, 5.0 / 12.0);
    CHECK(std::abs(cents_between(grid.measure(), expected)) < 1.0);
}

TEST_CASE("Preserving formants keeps a transposed voice's resonance where it was",
          "[engine][AUD-30][AUD-43]")
{
    // An octave up, the harmonics are at 220 Hz apart. Shifted with the
    // pitch, the resonance moves to 2 kHz, so the harmonic at 2.2 kHz is far
    // louder than the one at 1.1 kHz; kept, it stays at 1 kHz and the other
    // way round.
    const auto low_over_high = [](bool preserve) {
        Transposed grid(voiced(clip_frames));
        grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), 12);
        grid.project.set_clip_preserve_formants(grid.project.clip_at(grid.track, 0), preserve);
        grid.edited();
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        grid.take(4 * rate);
        return level_at(grid.heard, 1100.0, 2 * rate, 4 * rate)
               / level_at(grid.heard, 2200.0, 2 * rate, 4 * rate);
    };
    const double shifted = low_over_high(false);
    const double kept = low_over_high(true);
    CAPTURE(shifted, kept);
    CHECK(shifted < 0.5);
    CHECK(kept > 2.0);
}

TEST_CASE("A clip at its own speed plays its source directly only without transpose or detune",
          "[engine][AUD-32][AUD-43]")
{
    Transposed plain;
    REQUIRE(plain.engine.launch_clip(plain.track, plain.clip));
    plain.take(2 * rate);
    // Direct play: the sine as stored, to the last bit, once the voice has
    // faded in (a second in).
    const Samples source = sine(Transposed::source_hz, clip_frames);
    bool identical = true;
    for (std::size_t n = rate; n < 2 * rate; ++n) {
        identical = identical && plain.heard[n] == source[n];
    }
    CHECK(identical);

    Transposed detuned;
    detuned.project.set_clip_detune_cents(detuned.project.clip_at(detuned.track, 0), 1.0);
    detuned.edited();
    REQUIRE(detuned.engine.launch_clip(detuned.track, detuned.clip));
    detuned.take(2 * rate);
    bool differs = false;
    for (std::size_t n = rate; n < 2 * rate && !differs; ++n) {
        differs = detuned.heard[n] != source[n];
    }
    CHECK(differs);
}

TEST_CASE("Transposing a playing clip changes its pitch without a gap", "[engine][AUD-43][AUD-48]")
{
    Transposed grid;
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    grid.take(2 * rate);
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), 12);
    grid.edited();
    grid.take(3 * rate);
    CHECK(std::abs(cents_between(measured_hz(grid.heard, 3 * rate, 5 * rate), 880.0)) < 1.0);
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), 0);
    grid.edited();
    grid.take(3 * rate);
    CHECK(std::abs(cents_between(measured_hz(grid.heard, 7 * rate, 8 * rate), 440.0)) < 1.0);
}

TEST_CASE("Transpose and detune have limits and need High quality", "[engine][AUD-30][AUD-43]")
{
    Transposed grid;
    CHECK(AudioClip::max_transpose == 48);
    CHECK(AudioClip::max_detune_cents == 50.0);
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), 48);
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), -48);
    grid.project.set_clip_detune_cents(grid.project.clip_at(grid.track, 0), 50.0);
    grid.project.set_clip_detune_cents(grid.project.clip_at(grid.track, 0), -50.0);
    CHECK_THROWS_AS(grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0),
        49), std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0),
        -49), std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_detune_cents(grid.project.clip_at(grid.track, 0),
        50.5), std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_detune_cents(grid.project.clip_at(grid.track, 0), -51.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_detune_cents(grid.project.clip_at(grid.track, 0),
        std::nan("")),
                    std::invalid_argument);

    // Not in Repitch (AUD-30), and not unstretched.
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), 0);
    grid.project.set_clip_detune_cents(grid.project.clip_at(grid.track, 0), 0.0);
    grid.project.set_clip_stretch_mode(grid.project.clip_at(grid.track, 0), StretchMode::repitch);
    CHECK_THROWS_AS(grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0),
        2), std::invalid_argument);
    CHECK_THROWS_AS(grid.project.set_clip_detune_cents(grid.project.clip_at(grid.track, 0),
        2.0), std::invalid_argument);
    grid.project.set_clip_stretch_mode(grid.project.clip_at(grid.track, 0),
        StretchMode::high_quality);
    grid.project.set_clip_stretch(grid.project.clip_at(grid.track, 0), false);
    CHECK_THROWS_AS(grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0),
        2), std::invalid_argument);
}

TEST_CASE("A clip switched to Repitch plays untransposed, and transposed again in High quality",
          "[engine][AUD-30][AUD-43]")
{
    Transposed grid;
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), 12);
    grid.project.set_clip_stretch_mode(grid.project.clip_at(grid.track, 0), StretchMode::repitch);
    grid.edited();
    // At the clip's own speed, Repitch changes nothing.
    CHECK(std::abs(cents_between(grid.measure(), 440.0)) < 1.0);
}

TEST_CASE("A transposed clip survives a relaunch, loop wraps and pitch changes while it plays",
          "[engine][AUD-30][AUD-41][AUD-43][RT-1]")
{
    // Everything here runs on the audio thread, so under RealtimeSanitizer it
    // proves that a reset after a launch, a wrap of the loop and a new pitch
    // setting never allocate.
    Transposed grid;
    // A one-bar loop, so it wraps several times.
    grid.project.set_clip_loop(grid.project.clip_at(grid.track, 0),
        true, 0, 4 * evenflow::engine::ticks_per_quarter_note);
    grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), 19);
    grid.project.set_clip_detune_cents(grid.project.clip_at(grid.track, 0), -20.0);
    grid.edited();
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    grid.take(5 * rate);
    // Launched again, the voice starts from a reset stretcher.
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    grid.take(3 * rate);
    const double expected = Transposed::source_hz * std::pow(2.0, (19.0 - 0.2) / 12.0);
    CHECK(std::abs(cents_between(measured_hz(grid.heard, 6 * rate, 8 * rate), expected)) < 1.0);

    // New pitches, each a new set of stretchers, and back; with formants.
    for (const int semitones : {-30, 40, 0, -5}) {
        grid.project.set_clip_transpose(grid.project.clip_at(grid.track, 0), semitones);
        grid.project.set_clip_preserve_formants(grid.project.clip_at(grid.track, 0), semitones < 0);
        grid.edited();
        grid.take(2 * rate);
    }
    // A relaunch after those.
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    grid.take(2 * rate);
    CHECK(std::abs(cents_between(measured_hz(grid.heard, grid.heard.size() - rate,
                                             grid.heard.size()),
                                 Transposed::source_hz * std::pow(2.0, -5.0 / 12.0
                                                                          - 0.2 / 12.0)))
          < 1.0);
}
