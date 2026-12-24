// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Files for the window's tests to work with.

#include "../engine/wav_writer.hpp"
#include "app_window.hpp"

#include <evenflow/app/audio_settings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <string>
#include <vector>

namespace evenflow::test::ui {

// A tone for as long as it is said, in seconds.
inline void write_tone(const std::filesystem::path& file, double seconds = 1.0,
                       std::uint32_t sample_rate = 48'000)
{
    std::vector<float> samples(static_cast<std::size_t>(seconds * sample_rate));
    for (std::size_t n = 0; n < samples.size(); ++n) {
        samples[n] = 0.25F
                     * static_cast<float>(std::sin(2.0 * std::numbers::pi * 220.0
                                                   * static_cast<double>(n) / sample_rate));
    }
    write_file(file, float_wav_file(sample_rate, {samples}));
}

// Two seconds, with a tone struck each half a second.
inline void write_struck(const std::filesystem::path& file, std::size_t bars = 1)
{
    std::vector<float> samples(bars * 96'000);
    for (std::size_t n = 0; n < samples.size(); ++n) {
        const double since = static_cast<double>(n % 24'000) / 48'000.0;
        samples[n] = static_cast<float>(0.7 * std::sin(2.0 * std::numbers::pi * 440.0 * since)
                                        * std::exp(-since / 0.08));
    }
    write_file(file, float_wav_file(48'000, {samples}));
}

// A bar of four quarter notes from C4 up, at 120 BPM.
inline void write_midi(const std::filesystem::path& file)
{
    const Bytes track = {
        0x00, 0x90, 0x3C, 0x64, 0x60, 0x80, 0x3C, 0x00, // C4, a quarter note of 96 ticks
        0x00, 0x90, 0x3E, 0x64, 0x60, 0x80, 0x3E, 0x00, // D4
        0x00, 0x90, 0x40, 0x64, 0x60, 0x80, 0x40, 0x00, // E4
        0x00, 0x90, 0x41, 0x64, 0x60, 0x80, 0x41, 0x00, // F4
        0x00, 0xFF, 0x2F, 0x00,                         // the end
    };
    Bytes bytes = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, 'M', 'T', 'r', 'k', 0, 0, 0,
                   static_cast<std::uint8_t>(track.size())};
    bytes.insert(bytes.end(), track.begin(), track.end());
    write_file(file, bytes);
}

// Settings with CV outputs "CV 1" to "CV 4" after Main's two outputs, to give the
// app before it starts (AppWindow::Options::prepare).
inline void offer_cv_outputs(const AppWindow& app)
{
    app::AudioSettings settings;
    settings.outputs.set_count(6, "Out");
    for (std::size_t n = 0; n < 4; ++n) {
        REQUIRE(settings.outputs.rename_channel(2 + n, "CV " + std::to_string(n + 1)));
        REQUIRE(settings.outputs.mark_cv(2 + n));
    }
    REQUIRE(app::save_audio_settings(app.settings() / "audio.conf", settings));
}

} // namespace evenflow::test::ui
