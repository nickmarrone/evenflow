// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What an Audio Track hears of a hardware input of the audio device (TRK-31), as the
// device delivers it: no gain, filter or dither, and a sample that is not a number is
// silence (IO-7).

#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace evenflow::engine {

// The channels of the device that an input is, counted from 0.
struct InputChannels {
    std::uint32_t left = 0;
    std::optional<std::uint32_t> right; // none for a mono input, which goes to both sides

    friend bool operator==(const InputChannels&, const InputChannels&) = default;
};

// What came in with the block of the device, and where in it the part being rendered begins.
struct DeviceInputs {
    std::span<const float* const> channels{};
    std::size_t first = 0;

    // Null for a channel that the device does not have.
    [[nodiscard]] const float* channel(std::uint32_t number) const noexcept EVENFLOW_REALTIME
    {
        return number < channels.size() && channels[number] != nullptr ? channels[number] + first
                                                                       : nullptr;
    }
};

// Lets a track hear its input and no longer, and changes to another, without a click: one
// input fades out before the next fades in. Audio thread only; trivially copyable, so a
// newer render graph carries it over from the one it replaces.
class HeardInput {
public:
    // Before each part of a block: the input the track has now, if the device has it, and
    // whether it is to be heard.
    void follow(const std::optional<InputChannels>& input, bool heard,
                std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
    {
        if (from_ != input && is_silent()) {
            from_ = input;
        }
        share_.set_target(heard && from_ && from_ == input ? 1.0 : 0.0, ramp_frames);
    }

    // Whether there may be anything to hear after follow() with these.
    [[nodiscard]] bool sounds(const std::optional<InputChannels>& input, bool heard) const noexcept
        EVENFLOW_REALTIME
    {
        return !is_silent() || (heard && input);
    }

    // Adds what is heard in the next `frames` frames.
    void add_to(double* left, double* right, const DeviceInputs& inputs,
                std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        const float* const from_left = from_ ? inputs.channel(from_->left) : nullptr;
        const float* const from_right =
            from_ && from_->right ? inputs.channel(*from_->right) : from_left;
        if (is_silent() || (from_left == nullptr && from_right == nullptr)) {
            skip(frames);
            return;
        }
        const bool whole = share_.settled() && share_.value() == 1.0;
        const auto add = [whole](double& to, const float* from, std::size_t n, double by) noexcept
                             EVENFLOW_REALTIME {
            if (from != nullptr && std::isfinite(from[n])) {
                const double sample = static_cast<double>(from[n]);
                to += whole ? sample : by * sample;
            }
        };
        for (std::size_t n = 0; n < frames; ++n) {
            const double by = share_.next();
            add(left[n], from_left, n, by);
            add(right[n], from_right, n, by);
        }
    }

    void skip(std::size_t frames) noexcept EVENFLOW_REALTIME { share_.advance(frames); }

private:
    [[nodiscard]] bool is_silent() const noexcept EVENFLOW_REALTIME
    {
        return share_.settled() && share_.value() == 0.0;
    }

    std::optional<InputChannels> from_;
    GainRamp share_;
};

} // namespace evenflow::engine
