// SPDX-License-Identifier: AGPL-3.0-or-later

// Renders for choosing the reverb's tank by ear (#242): drums, a voice and a synth,
// all made here, through each candidate at three settings, written as WAV files
// to the folder that EVENFLOW_REVERB_RENDERS names. Hidden: run it by its tag,
//
//   EVENFLOW_REVERB_RENDERS=<folder> evenflow_tests '[.reverb-renders]'

#include "effect_measurements.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

constexpr double rate = 48000.0;
constexpr double two_pi = 2.0 * std::numbers::pi;

[[nodiscard]] std::optional<std::filesystem::path> renders_folder()
{
#ifdef _WIN32
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "EVENFLOW_REVERB_RENDERS") != 0 || value == nullptr) {
        return std::nullopt;
    }
    std::filesystem::path folder(value);
    std::free(value);
    return folder;
#else
    const char* value = std::getenv("EVENFLOW_REVERB_RENDERS");
    if (value == nullptr || *value == '\0') {
        return std::nullopt;
    }
    return std::filesystem::path(value);
#endif
}

[[nodiscard]] std::size_t frames_of(double seconds)
{
    return static_cast<std::size_t>(std::lround(seconds * rate));
}

// Little-endian WAV, 24-bit, stereo.
void write_wav(const std::filesystem::path& path, const StereoSignal& signal)
{
    std::ofstream file(path, std::ios::binary);
    const auto put = [&file](std::uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            file.put(static_cast<char>((value >> (8 * i)) & 0xffU));
        }
    };
    const auto frames = static_cast<std::uint32_t>(signal.left.size());
    const std::uint32_t data_bytes = frames * 2U * 3U;
    file.write("RIFF", 4);
    put(36U + data_bytes, 4);
    file.write("WAVEfmt ", 8);
    put(16U, 4);
    put(1U, 2);
    put(2U, 2);
    put(static_cast<std::uint32_t>(rate), 4);
    put(static_cast<std::uint32_t>(rate) * 6U, 4);
    put(6U, 2);
    put(24U, 2);
    file.write("data", 4);
    put(data_bytes, 4);
    for (std::uint32_t n = 0; n < frames; ++n) {
        for (const std::vector<double>* side : {&signal.left, &signal.right}) {
            const double sample = std::clamp((*side)[n], -1.0, 1.0);
            const auto value = static_cast<std::int32_t>(std::lround(sample * 8388607.0));
            put(static_cast<std::uint32_t>(value), 3);
        }
    }
}

void add(StereoSignal& to, std::size_t at, const std::vector<double>& sound, double pan)
{
    // Equal power, pan from -1 (left) to 1 (right).
    const double angle = (pan + 1.0) * std::numbers::pi / 4.0;
    for (std::size_t n = 0; n < sound.size() && at + n < to.left.size(); ++n) {
        to.left[at + n] += std::cos(angle) * sound[n];
        to.right[at + n] += std::sin(angle) * sound[n];
    }
}

[[nodiscard]] std::vector<double> kick()
{
    std::vector<double> sound(frames_of(0.4));
    double phase = 0.0;
    for (std::size_t n = 0; n < sound.size(); ++n) {
        const double t = static_cast<double>(n) / rate;
        phase += two_pi * (45.0 + 90.0 * std::exp(-t / 0.03)) / rate;
        sound[n] = 0.9 * std::sin(phase) * std::exp(-t / 0.12);
    }
    return sound;
}

[[nodiscard]] std::vector<double> snare(std::mt19937& source)
{
    std::vector<double> sound(frames_of(0.25));
    std::uniform_real_distribution<double> white(-1.0, 1.0);
    double low = 0.0;
    for (std::size_t n = 0; n < sound.size(); ++n) {
        const double t = static_cast<double>(n) / rate;
        const double hiss = white(source);
        low += 0.3 * (hiss - low);
        sound[n] = 0.5 * (hiss - low) * std::exp(-t / 0.06)
                   + 0.4 * std::sin(two_pi * 190.0 * t) * std::exp(-t / 0.04);
    }
    return sound;
}

[[nodiscard]] std::vector<double> hat(std::mt19937& source, double length)
{
    std::vector<double> sound(frames_of(length * 4.0));
    std::uniform_real_distribution<double> white(-1.0, 1.0);
    double last = 0.0;
    for (std::size_t n = 0; n < sound.size(); ++n) {
        const double t = static_cast<double>(n) / rate;
        const double hiss = white(source);
        sound[n] = 0.25 * (hiss - last) * std::exp(-t / length);
        last = hiss;
    }
    return sound;
}

// Two bars of a beat at 96 BPM, played twice, then silence for the tail.
[[nodiscard]] StereoSignal drums()
{
    const double beat = 60.0 / 96.0;
    StereoSignal out{std::vector<double>(frames_of(16 * beat + 4.0)),
                     std::vector<double>(frames_of(16 * beat + 4.0))};
    std::mt19937 source(7);
    const std::vector<double> low = kick();
    for (int bar = 0; bar < 4; ++bar) {
        const double start = bar * 4 * beat;
        for (const double at : {0.0, 1.5, 2.5}) {
            add(out, frames_of(start + at * beat), low, 0.0);
        }
        for (const double at : {1.0, 3.0}) {
            add(out, frames_of(start + at * beat), snare(source), 0.1);
        }
        for (int eighth = 0; eighth < 8; ++eighth) {
            add(out, frames_of(start + eighth * beat / 2.0),
                hat(source, eighth == 7 ? 0.12 : 0.025), -0.4);
        }
    }
    return out;
}

// A sung line: a pulse with vibrato through three formants that move from vowel
// to vowel, phrase by phrase.
[[nodiscard]] StereoSignal voice()
{
    struct Note {
        double start;
        double length;
        double hz;
        std::size_t vowel;
    };
    constexpr std::array<Note, 9> notes{{{0.2, 0.5, 220.0, 0},
                                         {0.75, 0.5, 246.9, 1},
                                         {1.3, 1.0, 261.6, 2},
                                         {2.9, 0.4, 293.7, 0},
                                         {3.35, 0.4, 261.6, 1},
                                         {3.8, 0.4, 246.9, 2},
                                         {4.25, 1.2, 220.0, 0},
                                         {6.2, 0.3, 329.6, 1},
                                         {6.55, 0.25, 293.7, 2}}};
    constexpr std::array<std::array<double, 3>, 3> formants{
        {{700.0, 1220.0, 2600.0}, {400.0, 2000.0, 2550.0}, {450.0, 800.0, 2830.0}}};
    StereoSignal out{std::vector<double>(frames_of(10.0)), std::vector<double>(frames_of(10.0))};
    for (const Note& note : notes) {
        std::vector<double> sound(frames_of(note.length));
        double phase = 0.0;
        std::array<std::array<double, 2>, 3> state{};
        for (std::size_t n = 0; n < sound.size(); ++n) {
            const double t = static_cast<double>(n) / rate;
            const double hz = note.hz * (1.0 + 0.006 * std::sin(two_pi * 5.5 * t) * std::min(1.0, t / 0.2));
            phase += hz / rate;
            phase -= std::floor(phase);
            const double pulse = phase < 0.4 ? std::sin(std::numbers::pi * phase / 0.4) : 0.0;
            double sum = 0.0;
            for (std::size_t f = 0; f < 3; ++f) {
                // A two-pole resonator, 80 Hz wide.
                const double r = std::exp(-std::numbers::pi * 80.0 / rate);
                const double c = 2.0 * r * std::cos(two_pi * formants[note.vowel][f] / rate);
                const double y = (1.0 - r) * pulse + c * state[f][0] - r * r * state[f][1];
                state[f][1] = state[f][0];
                state[f][0] = y;
                sum += y / static_cast<double>(f + 1);
            }
            const double envelope = std::min({1.0, t / 0.03, (note.length - t) / 0.05});
            sound[n] = 0.6 * sum * envelope;
        }
        add(out, frames_of(note.start), sound, 0.0);
    }
    return out;
}

// Short chords of detuned saws through a closing low-pass.
[[nodiscard]] StereoSignal synth()
{
    constexpr std::array<std::array<double, 3>, 4> chords{{{220.0, 261.6, 329.6},
                                                          {174.6, 220.0, 261.6},
                                                          {196.0, 246.9, 293.7},
                                                          {164.8, 207.7, 246.9}}};
    StereoSignal out{std::vector<double>(frames_of(9.0)), std::vector<double>(frames_of(9.0))};
    for (std::size_t c = 0; c < chords.size(); ++c) {
        for (int hit = 0; hit < 2; ++hit) {
            const double start = 0.1 + static_cast<double>(c) * 1.2 + hit * 0.45;
            for (std::size_t v = 0; v < 3; ++v) {
                for (const double detune : {-0.004, 0.004}) {
                    std::vector<double> sound(frames_of(0.35));
                    double phase = 0.0;
                    double low = 0.0;
                    for (std::size_t n = 0; n < sound.size(); ++n) {
                        const double t = static_cast<double>(n) / rate;
                        phase += chords[c][v] * (1.0 + detune) / rate;
                        phase -= std::floor(phase);
                        const double cutoff = 300.0 + 4000.0 * std::exp(-t / 0.08);
                        low += (1.0 - std::exp(-two_pi * cutoff / rate)) * ((2.0 * phase - 1.0) - low);
                        sound[n] = 0.08 * low * std::min({1.0, t / 0.003, (0.35 - t) / 0.02});
                    }
                    add(out, frames_of(start), sound, detune < 0.0 ? -0.5 : 0.5);
                }
            }
        }
    }
    return out;
}

// Every source peaks at -6 dB, so that none clips through the reverb.
[[nodiscard]] StereoSignal at_half(StereoSignal signal)
{
    double peak = 0.0;
    for (const std::vector<double>* side : {&signal.left, &signal.right}) {
        for (const double sample : *side) {
            peak = std::max(peak, std::abs(sample));
        }
    }
    for (std::vector<double>* side : {&signal.left, &signal.right}) {
        for (double& sample : *side) {
            sample *= 0.5 / peak;
        }
    }
    return signal;
}

struct Preset {
    const char* name;
    double size;
    double decay;
    double mix;
};

} // namespace

TEST_CASE("The reverb's candidates are rendered for listening", "[.reverb-renders]")
{
    const std::optional<std::filesystem::path> folder = renders_folder();
    if (!folder) {
        SKIP("EVENFLOW_REVERB_RENDERS names no folder");
    }
    std::filesystem::create_directories(*folder);

    struct Source {
        const char* name;
        StereoSignal signal;
    };
    const std::array<Source, 3> sources{
        {{"drums", at_half(drums())}, {"voice", at_half(voice())}, {"synth", at_half(synth())}}};
    constexpr std::array<Preset, 3> presets{{{"room", 15.0, 0.7, 30.0},
                                             {"hall", 60.0, 2.5, 35.0},
                                             {"long", 90.0, 8.0, 40.0}}};
    constexpr std::array<const char*, ReverbCandidate::count> candidates{"network", "loop"};

    for (const Source& source : sources) {
        write_wav(*folder / (std::string(source.name) + "-dry.wav"), source.signal);
        for (std::size_t c = 0; c < candidates.size(); ++c) {
            for (const Preset& preset : presets) {
                MeasuredEffect reverb(EffectKind::reverb, rate);
                reverb.set(ReverbSetting::candidate, static_cast<double>(c));
                reverb.set(ReverbSetting::size, preset.size);
                reverb.set(ReverbSetting::decay, preset.decay);
                reverb.set(ReverbSetting::mix, preset.mix);
                const StereoSignal out = reverb.run(source.signal);
                for (const double sample : out.left) {
                    REQUIRE(std::isfinite(sample));
                }
                write_wav(*folder
                              / (std::string(source.name) + "-" + preset.name + "-"
                                 + candidates[c] + ".wav"),
                          out);
            }
        }
    }
    // The impulse response of each, all wet, at the settings it starts with.
    for (std::size_t c = 0; c < candidates.size(); ++c) {
        MeasuredEffect reverb(EffectKind::reverb, rate);
        reverb.set(ReverbSetting::candidate, static_cast<double>(c));
        StereoSignal click{std::vector<double>(frames_of(5.0)), std::vector<double>(frames_of(5.0))};
        click.left[0] = 1.0;
        click.right[0] = 1.0;
        write_wav(*folder / (std::string("impulse-") + candidates[c] + ".wav"), reverb.run(click));
    }
}
