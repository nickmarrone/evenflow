// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// Fades a sound out so that what makes it can be emptied without a click, and in again:
// for all that is heard (TR-14), or for one track (SIG-6). Audio thread.
class Clearing {
public:
    Clearing() noexcept { share_.set_target(1.0, 0); }

    // Fades out over `fade_frames` from now on.
    void begin(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
    {
        stage_ = Stage::fades_out;
        share_.set_target(0.0, fade_frames);
    }

    // Whether all of the sound is heard, and goes on being so: next() stays at 1.
    [[nodiscard]] bool open() const noexcept EVENFLOW_REALTIME
    {
        return share_.settled() && share_.value() == 1.0;
    }
    // How much of the next frame is heard.
    [[nodiscard]] double next() noexcept EVENFLOW_REALTIME { return share_.next(); }
    void advance(std::size_t frames) noexcept EVENFLOW_REALTIME { share_.advance(frames); }

    // Fades the next `frames` frames of both sides of a sound.
    void apply(double* left, double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        if (open()) {
            return;
        }
        for (std::size_t n = 0; n < frames; ++n) {
            const double share = next();
            left[n] *= share;
            right[n] *= share;
        }
    }

    // After each block: whether nothing is heard any more, and all is to be emptied now.
    // Then it stays silent for `silent_blocks` blocks, and fades in over `fade_frames`.
    [[nodiscard]] bool end_block(int silent_blocks, std::size_t fade_frames) noexcept
        EVENFLOW_REALTIME
    {
        const bool empties = stage_ == Stage::fades_out && share_.settled();
        if (empties) {
            stage_ = Stage::silent;
            blocks_ = 0;
        } else if (stage_ == Stage::silent) {
            ++blocks_;
        }
        if (stage_ == Stage::silent && blocks_ >= silent_blocks) {
            stage_ = Stage::none;
            share_.set_target(1.0, fade_frames);
        }
        return empties;
    }

private:
    enum class Stage : std::uint8_t { none, fades_out, silent };
    Stage stage_ = Stage::none;
    int blocks_ = 0;
    GainRamp share_;
};

} // namespace evenflow::engine
