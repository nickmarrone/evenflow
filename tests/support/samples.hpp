// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the tests ask of the samples they rendered, of one channel or of several.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <ranges>
#include <vector>

namespace evenflow::test {

// The largest step between two samples in a row, the first after `before`. A click is a step
// far larger than the sound's own.
template <std::ranges::forward_range Samples>
[[nodiscard]] std::ranges::range_value_t<Samples> largest_step(
    const Samples& samples, std::ranges::range_value_t<Samples> before)
{
    std::ranges::range_value_t<Samples> largest{};
    for (const auto sample : samples) {
        largest = std::max(largest, std::abs(sample - before));
        before = sample;
    }
    return largest;
}

template <std::ranges::forward_range Samples>
[[nodiscard]] std::ranges::range_value_t<Samples> largest_step(const Samples& samples)
{
    return std::ranges::empty(samples) ? std::ranges::range_value_t<Samples>{}
                                       : largest_step(samples, *std::ranges::begin(samples));
}

// For a part of one, given as {from, to}.
[[nodiscard]] inline float largest_step(const std::vector<float>& samples)
{
    return samples.empty() ? 0.0f : largest_step(samples, samples.front());
}

// The largest over every channel. It has a name of its own, as {from, to} would make channels
// too, of silence.
[[nodiscard]] inline float largest_step_of_any(const std::vector<std::vector<float>>& channels)
{
    float largest = 0.0f;
    for (const std::vector<float>& channel : channels) {
        largest = std::max(largest, largest_step(channel));
    }
    return largest;
}

// The largest step into one of the samples from `from` until before `to`.
[[nodiscard]] inline float largest_step_within(const std::vector<float>& samples, std::size_t from,
                                               std::size_t to)
{
    float largest = 0.0f;
    for (std::size_t n = std::max<std::size_t>(from, 1); n < std::min(to, samples.size()); ++n) {
        largest = std::max(largest, std::abs(samples[n] - samples[n - 1]));
    }
    return largest;
}

[[nodiscard]] inline bool silent(const std::vector<float>& samples)
{
    return std::ranges::all_of(samples, [](float sample) { return sample == 0.0f; });
}

// Those from `from` until before `to`, or as many of them as there are.
[[nodiscard]] inline bool silent(const std::vector<float>& samples, std::size_t from,
                                 std::size_t to)
{
    return std::all_of(samples.begin() + static_cast<std::ptrdiff_t>(from),
                       samples.begin() + static_cast<std::ptrdiff_t>(std::min(to, samples.size())),
                       [](float sample) { return sample == 0.0f; });
}

// The frames at which there is any sound.
[[nodiscard]] inline std::vector<std::size_t> heard_at(const std::vector<float>& samples)
{
    std::vector<std::size_t> frames;
    for (std::size_t n = 0; n < samples.size(); ++n) {
        if (samples[n] != 0.0f) {
            frames.push_back(n);
        }
    }
    return frames;
}

// From `from` on, `late` is `samples`, `frames` later and `gain` times as loud, to within
// rounding.
[[nodiscard]] inline bool same_sound(const std::vector<float>& late,
                                     const std::vector<float>& samples, std::size_t frames = 0,
                                     float gain = 1.0f, std::size_t from = 0)
{
    for (std::size_t n = from; n < late.size(); ++n) {
        if (std::abs(late[n] - (n < frames ? 0.0f : gain * samples[n - frames])) > 2.0e-6f) {
            return false;
        }
    }
    return true;
}

} // namespace evenflow::test
