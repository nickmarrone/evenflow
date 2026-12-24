// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/sound_memory.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

SoundMemory::SoundMemory(std::uint32_t channels, std::uint32_t sample_rate, double seconds)
    : channels_(std::max(channels, 1U)),
      sample_rate_(std::max(sample_rate, 1U)),
      reach_(static_cast<std::uint64_t>(std::max(seconds, 1.0) * sample_rate_)),
      part_frames_(static_cast<std::size_t>(seconds_in_part * sample_rate_)),
      // One that is being filled, and one between that and the oldest for whoever reads.
      parts_(static_cast<std::size_t>((reach_ + part_frames_ - 1) / part_frames_) + 2)
{
    make_room();
}

void SoundMemory::make_room()
{
    std::size_t ready = ready_.load(std::memory_order_relaxed);
    const std::uint64_t wanted = frames() / part_frames_ + parts_ahead;
    while (ready < parts_.size() && ready < wanted) {
        parts_[ready] = std::make_unique<float[]>(part_frames_ * channels_);
        ready_.store(++ready, std::memory_order_release);
    }
}

std::optional<std::uint64_t> SoundMemory::from_frame() const noexcept
{
    return frames() > 0 ? std::optional(from_.load(std::memory_order_relaxed)) : std::nullopt;
}

void SoundMemory::write(const float* left, const float* right, std::size_t frames,
                        std::uint64_t device_frame) noexcept EVENFLOW_REALTIME
{
    const std::uint64_t before = frames_.load(std::memory_order_relaxed);
    if (before == 0) {
        from_.store(device_frame, std::memory_order_relaxed);
    }
    const std::size_t ready = ready_.load(std::memory_order_acquire);
    for (std::size_t done = 0; done < frames;) {
        const std::uint64_t at = before + done;
        const auto part = static_cast<std::size_t>(at / part_frames_ % parts_.size());
        const auto in_part = static_cast<std::size_t>(at % part_frames_);
        const std::size_t count = std::min(frames - done, part_frames_ - in_part);
        if (part < ready) {
            float* const to = parts_[part].get() + in_part * channels_;
            for (std::size_t n = 0; n < count; ++n) {
                const auto sound = [&](const float* from) noexcept EVENFLOW_REALTIME {
                    return from != nullptr && std::isfinite(from[done + n]) ? from[done + n]
                                                                            : 0.0F;
                };
                to[n * channels_] = sound(left);
                if (channels_ > 1) {
                    to[n * channels_ + 1] = sound(right);
                }
            }
        }
        done += count;
    }
    frames_.store(before + frames, std::memory_order_release);
}

std::optional<std::vector<std::vector<float>>> SoundMemory::read(std::uint64_t from,
                                                                 std::size_t count) const
{
    if (from + count > frames()) {
        return std::nullopt;
    }
    std::vector<std::vector<float>> sound(channels_, std::vector<float>(count));
    const std::size_t ready = ready_.load(std::memory_order_acquire);
    const std::uint64_t safe = (parts_.size() - 1) * part_frames_;
    for (std::size_t done = 0; done < count;) {
        const std::uint64_t at = from + done;
        if (frames() > at + safe) {
            return std::nullopt; // it is being written over, or soon
        }
        const auto part = static_cast<std::size_t>(at / part_frames_ % parts_.size());
        const auto in_part = static_cast<std::size_t>(at % part_frames_);
        const std::size_t frames_here = std::min(count - done, part_frames_ - in_part);
        if (part < ready) {
            const float* const there = parts_[part].get() + in_part * channels_;
            for (std::size_t channel = 0; channel < channels_; ++channel) {
                for (std::size_t n = 0; n < frames_here; ++n) {
                    sound[channel][done + n] = there[n * channels_ + channel];
                }
            }
        }
        done += frames_here;
    }
    return sound;
}

} // namespace evenflow::engine
