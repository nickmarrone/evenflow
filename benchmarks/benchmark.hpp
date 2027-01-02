// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The benchmarks for the performance targets (PERF-1 to PERF-6, PERF-8 to PERF-11, PERF-13 to
// PERF-18, PERF-20 to PERF-25), each judged against its target. against_milestone.py measures
// PERF-7, PERF-12, PERF-19 and PERF-26.

#include "job_progress.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/devices.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace evenflow::benchmark {

struct Options {
    // Runs just enough to see that the benchmark works; what it measures then
    // says nothing about the target.
    bool brief = false;
    // Where the benchmarks keep the files they make, until they are done.
    std::filesystem::path folder;
};

struct Result {
    bool passed = false;
    std::string measured; // one line: what was measured, and the target
};

// 64 stretched stereo Audio Tracks at 48 kHz and 128 frames (PERF-1).
Result stretched_tracks(const Options& options, JobProgress& progress);
// What most of their time goes into, by itself.
Result fourier_transform(const Options& options, JobProgress& progress);
// An LFO driving 256 Destinations (PERF-2).
Result lfo_destinations(const Options& options, JobProgress& progress);
// Opening a Project with 64 tracks (PERF-3).
Result open_project(const Options& options, JobProgress& progress);
// The tracks of PERF-1 in Groups, with effects and Sends (PERF-4).
Result grouped_mix(const Options& options, JobProgress& progress);
// The tracks of PERF-1 on the Timeline, in a loop of four bars, and with a locate every five
// seconds (PERF-9).
Result timeline_loop(const Options& options, JobProgress& progress);
Result timeline_locate(const Options& options, JobProgress& progress);
// 2000 clips on the Timeline with automation and ramps of the tempo (PERF-8).
Result timeline_song(const Options& options, JobProgress& progress);
// Edits of one clip or point among 2000 clips and 100 000 points (PERF-10).
Result timeline_edits(const Options& options, JobProgress& progress);
// Opening that Project (PERF-13).
Result open_timeline(const Options& options, JobProgress& progress);
// Exporting the tracks of PERF-4 (PERF-11).
Result timeline_export(const Options& options, JobProgress& progress);
// 64 voices with three Modulators each (PERF-5).
Result voice_modulators(const Options& options, JobProgress& progress);
// One of each effect that has a target (PERF-6).
Result effects(const Options& options, JobProgress& progress);

// 32 inputs recorded for ten minutes, while half of the tracks of PERF-4 play (PERF-14).
Result recorded_inputs(const Options& options, JobProgress& progress);
// 64 tracks with stretched clips of ten minutes from the disk (PERF-15).
Result from_the_disk(const Options& options, JobProgress& progress);
// What 40 tracks of ten minutes take of memory, and how long they take to open (PERF-16).
Result sound_in_memory(const Options& options, JobProgress& progress);
// The transients and the tempo of ten minutes (PERF-17).
Result found_transients(const Options& options, JobProgress& progress);
// 64 tracks in Slices beside the same in Smooth (PERF-18).
Result slices(const Options& options, JobProgress& progress);
// 64 CV modules of four channels, beside the same without them (PERF-20).
Result cv_modules(const Options& options, JobProgress& progress);
// 1000 controller mappings with 32 knobs that move at once (PERF-21).
Result controller_mappings(const Options& options, JobProgress& progress);
// One of each effect of milestone 5 (PERF-22).
Result later_effects(const Options& options, JobProgress& progress);
// Each character of the Classic Filter (PERF-27).
Result classic_filter(const Options& options, JobProgress& progress);
// 32 MIDI Tracks with MIDI effects, a groove and notes that bend (PERF-23).
Result expressive_notes(const Options& options, JobProgress& progress);
// The tracks of PERF-4 are frozen while they play (PERF-24).
Result freezing(const Options& options, JobProgress& progress);
// 100 000 sounds listed while a song plays, and the browser opened (PERF-25).
Result browser_list(const Options& options, JobProgress& progress);

// A parametric EQ with all eight bands at work, and a compressor that is never at rest.
engine::EffectDevice working_eq();
engine::EffectDevice working_compressor();

// A new folder in `parent`, removed with everything in it at the end.
class WorkFolder {
public:
    explicit WorkFolder(const std::filesystem::path& parent)
    {
        std::random_device random;
        path_ = parent / ("benchmark-" + std::to_string(random()));
        if (!std::filesystem::create_directories(path_)) {
            throw std::runtime_error("the folder " + path_.string() + " exists already");
        }
    }
    ~WorkFolder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;
    WorkFolder(WorkFolder&&) = delete;
    WorkFolder& operator=(WorkFolder&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

// A stereo loop of `beats` beats at `bpm` with something for Rubber Band to
// do: a chord that differs with `variant` and between the sides, and a burst
// of noise on each beat. 16-bit, as most of a user's files are.
inline test::Bytes loop_file(std::uint32_t sample_rate, double bpm, int beats, unsigned variant)
{
    const double beat_frames = 60.0 / bpm * sample_rate;
    const auto frames = static_cast<std::size_t>(beat_frames * beats);
    const double root = 110.0 * std::exp2(static_cast<double>(variant % 24) / 12.0);
    std::uint32_t noise = 20261213U + variant;
    test::Bytes data;
    data.reserve(frames * 4);
    for (std::size_t n = 0; n < frames; ++n) {
        const double seconds = static_cast<double>(n) / sample_rate;
        const double into_beat = std::fmod(static_cast<double>(n), beat_frames) / sample_rate;
        noise = noise * 1664525U + 1013904223U;
        const double hit = (static_cast<double>(noise >> 8U) / (1U << 23U) - 1.0)
                           * std::exp(-into_beat * 40.0);
        for (const double detune : {1.0, 1.003}) {
            double sample = 0.3 * hit;
            for (const double ratio : {1.0, 1.26, 1.5, 4.0}) {
                sample += 0.12
                          * std::sin(2.0 * std::numbers::pi * root * ratio * detune * seconds);
            }
            test::append_i16(data, static_cast<std::int16_t>(std::lround(sample * 32000.0)));
        }
    }
    return test::wav_file({.sample_rate = sample_rate}, data);
}

} // namespace evenflow::benchmark
