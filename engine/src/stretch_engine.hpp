// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The interface every high-quality Stretch engine implements (ADR 0009), and
// the stretchers a track's voices play through.

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace evenflow::engine {

// Changes the timing of stereo audio fed to it in order, without changing its
// pitch. Made on the UI thread, where it allocates all it needs; every other
// call is made on the audio thread and never allocates, locks or waits (RT-1).
class StretchEngine {
public:
    // The most frames push() takes at once.
    static constexpr std::size_t max_push = 2048;

    StretchEngine() = default;
    StretchEngine(const StretchEngine&) = delete;
    StretchEngine& operator=(const StretchEngine&) = delete;
    virtual ~StretchEngine() = default;

    // Forgets every frame fed, as if new.
    virtual void reset() noexcept EVENFLOW_REALTIME = 0;
    // Output frames for each input frame, from the next push() on.
    virtual void set_ratio(double ratio) noexcept EVENFLOW_REALTIME = 0;
    // The input frames to feed before the first one that counts, and the
    // output frames to drop once they come out. Output frame 0 is then input
    // frame 0, so nothing is late (AUD-34).
    //
    // It takes its input in windows 2 * start_pad() frames long, as soon as it
    // has a whole one. The middle of a window lands start_delay() frames after
    // the output there was before it was taken.
    [[nodiscard]] virtual std::size_t start_pad() const noexcept EVENFLOW_REALTIME = 0;
    [[nodiscard]] virtual std::size_t start_delay() const noexcept EVENFLOW_REALTIME = 0;
    // With no output ready: the input frames still missing from the next
    // window. Fed just those, it takes that window and no more.
    [[nodiscard]] virtual std::size_t wanted() const noexcept EVENFLOW_REALTIME = 0;
    // Feeds `frames` frames, at most max_push.
    virtual void push(const float* left, const float* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME = 0;
    // The output frames ready to pull.
    [[nodiscard]] virtual std::size_t available() const noexcept EVENFLOW_REALTIME = 0;
    // Takes up to `frames` of the output frames ready; returns how many it took.
    virtual std::size_t pull(float* left, float* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME = 0;
};

// Rubber Band in real-time mode (AUD-30's High quality). UI thread; allocates.
[[nodiscard]] std::unique_ptr<StretchEngine> make_rubber_band_engine(std::uint32_t sample_rate);

class StretcherPool;

// A StretchEngine and room for one voice to feed it and fetch from it.
struct Stretcher {
    std::unique_ptr<StretchEngine> engine;
    std::vector<float> in_left;
    std::vector<float> in_right;
    std::vector<float> out_left;
    std::vector<float> out_right;
    StretcherPool* pool = nullptr;
    bool taken = false;
};

// The stretchers of one track: one for each voice its player can sound at
// once (the clip playing and three fading out). Made on the UI thread for the
// device's sample rate, and shared by every render graph that plays the track,
// so a voice carried into a newer graph keeps its stretcher. Only the audio
// thread takes and gives back.
class StretcherPool {
public:
    static constexpr std::size_t size = 4;

    explicit StretcherPool(std::uint32_t sample_rate);
    // Each stretcher points back to its pool, which therefore stays put.
    StretcherPool(const StretcherPool&) = delete;
    StretcherPool& operator=(const StretcherPool&) = delete;

    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return sample_rate_; }
    // A free stretcher, or nullptr if all are taken.
    [[nodiscard]] Stretcher* take() noexcept EVENFLOW_REALTIME;
    static void give_back(Stretcher* stretcher) noexcept EVENFLOW_REALTIME;

private:
    std::uint32_t sample_rate_;
    std::array<Stretcher, size> stretchers_;
};

} // namespace evenflow::engine
