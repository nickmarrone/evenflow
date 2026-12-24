// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/round_trip_test.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::engine {

namespace {

// Noise that is like itself nowhere but where it lies on itself: each sample is at the
// level or at minus it, by a shift register of 11 bits that goes through all it can hold.
constexpr std::size_t sound_frames = (1U << 11) - 1;

std::vector<float> test_sound()
{
    std::vector<float> sound(sound_frames);
    std::uint32_t bits = 1;
    for (float& sample : sound) {
        sample = static_cast<float>((bits & 1U) != 0 ? RoundTripTest::level : -RoundTripTest::level);
        const std::uint32_t next = (bits ^ (bits >> 2)) & 1U;
        bits = (bits >> 1) | (next << 10);
    }
    return sound;
}

// Several sums at a time, so that a compiler can work them out together.
double product(const float* a, const float* b, std::size_t count) noexcept
{
    std::array<float, 16> sums{};
    std::size_t n = 0;
    for (; n + sums.size() <= count; n += sums.size()) {
        for (std::size_t lane = 0; lane < sums.size(); ++lane) {
            sums[lane] += a[n + lane] * b[n + lane];
        }
    }
    double sum = 0.0;
    for (const float each : sums) {
        sum += static_cast<double>(each);
    }
    for (; n < count; ++n) {
        sum += static_cast<double>(a[n]) * static_cast<double>(b[n]);
    }
    return sum;
}

} // namespace

std::optional<std::uint32_t> find_sound(std::span<const float> sound, std::span<const float> heard)
{
    // At most this much fainter: what leaks from an output into an input that nothing is
    // joined to is fainter still.
    constexpr double faintest = 0.001; // -60 dB
    // How like it what is found is, from 0 to 1. Noise comes to about 0.1 somewhere.
    constexpr double likeness = 0.3;

    if (sound.empty() || heard.size() < sound.size()) {
        return std::nullopt;
    }
    std::vector<double> energy(heard.size() + 1); // of all before
    for (std::size_t n = 0; n < heard.size(); ++n) {
        energy[n + 1] = energy[n] + static_cast<double>(heard[n]) * static_cast<double>(heard[n]);
    }
    const double sound_energy = product(sound.data(), sound.data(), sound.size());
    const double least = faintest * sound_energy;
    std::optional<std::uint32_t> found;
    double largest = 0.0;
    for (std::size_t at = 0; at + sound.size() <= heard.size(); ++at) {
        const double here = energy[at + sound.size()] - energy[at];
        // No product is larger than this, so most places are done with quickly.
        const double most = std::sqrt(std::max(here, 0.0) * sound_energy);
        if (most < least || most <= largest) {
            continue;
        }
        const double like = std::fabs(product(sound.data(), heard.data() + at, sound.size()));
        if (like > largest && like >= least && like >= likeness * most) {
            largest = like;
            found = static_cast<std::uint32_t>(at);
        }
    }
    return found;
}

bool RoundTripTest::begin(std::uint32_t output, std::uint32_t input, double sample_rate)
{
    if (state() == State::running) {
        return false;
    }
    output_ = output;
    input_ = input;
    sound_ = test_sound();
    heard_.assign(sound_.size() + static_cast<std::size_t>(std::lround(wait_seconds * sample_rate)),
                  0.0f);
    at_ = 0;
    cancelled_.store(false, std::memory_order_relaxed);
    state_.store(State::running, std::memory_order_release);
    return true;
}

void RoundTripTest::cancel() noexcept
{
    cancelled_.store(true, std::memory_order_relaxed);
}

std::optional<std::uint32_t> RoundTripTest::frames() const
{
    return state() == State::done ? find_sound(sound_, heard_) : std::nullopt;
}

std::optional<std::uint32_t> RoundTripTest::input() const noexcept EVENFLOW_REALTIME
{
    return state() == State::running ? std::optional(input_) : std::nullopt;
}

void RoundTripTest::hear(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    if (state() != State::running || input_ >= block.inputs.size()
        || block.inputs[input_] == nullptr) {
        return;
    }
    const std::size_t count = std::min<std::size_t>(block.frames, heard_.size() - at_);
    for (std::size_t n = 0; n < count; ++n) {
        const float sample = block.inputs[input_][n];
        heard_[at_ + n] = std::isfinite(sample) ? sample : 0.0f;
    }
}

void RoundTripTest::play(const AudioBlock& block, bool stops) noexcept EVENFLOW_REALTIME
{
    if (state() != State::running) {
        return;
    }
    if (stops || cancelled_.load(std::memory_order_relaxed)) {
        state_.store(State::stopped, std::memory_order_release);
        return;
    }
    if (output_ < block.outputs.size()) {
        const std::size_t from = std::min(at_, sound_.size());
        const std::size_t count = std::min<std::size_t>(block.frames, sound_.size() - from);
        for (std::size_t n = 0; n < count; ++n) {
            block.outputs[output_][n] += sound_[from + n];
        }
    }
    at_ = std::min(at_ + block.frames, heard_.size());
    if (at_ == heard_.size()) {
        state_.store(State::done, std::memory_order_release);
    }
}

} // namespace evenflow::engine
