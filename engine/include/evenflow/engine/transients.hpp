// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>

#include <atomic>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::engine {

// A moment of a file where a sound begins sharply (AUD-51).
struct Transient {
    std::size_t frame = 0;
    // How much louder it gets there, in decibels against the loudest moment of the file: 0 or
    // less.
    float strength_db = 0.0f;

    friend bool operator==(const Transient&, const Transient&) = default;
};

// The weakest a transient may be to count at a Sensitivity of 0 to 1 (AUD-53): at 0 none
// does, at 1 everything that was found.
[[nodiscard]] constexpr float weakest_transient_db(double sensitivity) noexcept
{
    return sensitivity > 0.0 ? static_cast<float>(-72.0 * sensitivity) : 1.0F;
}

// Finds the transients of `audio`, in order, whatever their strength. It reads the audio from
// start to end once, in blocks. Not on the audio thread.
//
// The sound is split into four bands, so that a hi-hat is seen over the ringing of a kick. In
// each, a transient is where the level within 10 ms gets well above the loudest of the 30 ms
// before; a steady tone, a slow swell and the noise of a decay never do.
[[nodiscard]] std::vector<Transient> find_transients(const AudioData& audio);
// Only those of the first `frames` frames of it.
[[nodiscard]] std::vector<Transient> find_transients(const AudioData& audio, std::size_t frames);

// The transients of one file, found in the background (AUD-51): one thread calls set() once;
// any other may read meanwhile without locking. A clip does not wait for them.
class FoundTransients {
public:
    [[nodiscard]] bool complete() const noexcept
    {
        return complete_.load(std::memory_order_acquire);
    }
    // None until complete().
    [[nodiscard]] std::span<const Transient> all() const noexcept
    {
        return complete() ? std::span<const Transient>(found_) : std::span<const Transient>();
    }
    // Once only.
    void set(std::vector<Transient> found) noexcept
    {
        found_ = std::move(found);
        complete_.store(true, std::memory_order_release);
    }

private:
    std::vector<Transient> found_;
    std::atomic<bool> complete_{false};
};

} // namespace evenflow::engine
