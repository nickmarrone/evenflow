// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The interface every high-quality Stretch engine implements (ADR 0009), and
// the stretchers a track's voices play through.

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <atomic>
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

// What a stretcher does to pitch (AUD-43): the factor the output's frequencies
// are multiplied by, whatever the time ratio, and whether the timbre's formants
// stay where they were. It is fixed for the life of a stretcher: Rubber Band
// makes its resampler for a pitch on the thread that sets it, so a change
// takes a stretcher made for the new pitch.
struct PitchSetting {
    double scale = 1.0;
    bool preserve_formants = false;
    friend constexpr bool operator==(const PitchSetting&, const PitchSetting&) noexcept = default;
};

// Rubber Band in real-time mode (AUD-30's High quality), moving the pitch as
// `pitch` says. UI thread; allocates, and for a pitch other than 1 readies
// everything its audio-thread calls will need.
[[nodiscard]] std::unique_ptr<StretchEngine> make_rubber_band_engine(std::uint32_t sample_rate,
                                                                     PitchSetting pitch = {});

// How a StretcherPool makes its engines.
using MakeStretchEngine = std::unique_ptr<StretchEngine> (*)(std::uint32_t sample_rate,
                                                             PitchSetting pitch);

class StretcherPool;

// A StretchEngine and room for one voice to feed it and fetch from it.
//
// Pushing a whole window is the heavy step of stretching. The voice can leave it
// to whoever comes first (leave_step()): another thread in the time between two
// blocks, or the voice itself once it needs what comes of it (ADR 0016). Until
// the step is done the engine is not the voice's: output_ready(), finish_step()
// or drop_step() come before anything else it does with it.
struct Stretcher {
    std::unique_ptr<StretchEngine> engine;
    std::vector<float> in_left;
    std::vector<float> in_right;
    std::vector<float> out_left;
    std::vector<float> out_right;
    StretcherPool* pool = nullptr;
    bool taken = false;

    // ---- The voice, on the audio thread or a worker rendering its track -------

    // Leaves pushing the first `frames` frames of in_left and in_right.
    void leave_step(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Whether it left a step and has not finished or dropped it since, whoever has
    // done it by now: this does not depend on them.
    [[nodiscard]] bool step_due() const noexcept { return due_; }
    // Does the step that was left, or waits for who is at it.
    void finish_step() noexcept EVENFLOW_REALTIME;
    // Forgets the step that was left, waiting for who is at it if it has begun,
    // and the output put aside.
    void drop_step() noexcept EVENFLOW_REALTIME;

    // Puts the engine's output aside, which must be at most max_push frames, so
    // that the engine has none and can say what it wants next. With none put
    // aside before. It stays in out_left and out_right until taken.
    void put_output_aside() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::size_t output_aside() const noexcept { return aside_; }
    // The frames ready to take, after finishing the step that was left unless
    // there is output put aside from before it.
    [[nodiscard]] std::size_t output_ready() noexcept EVENFLOW_REALTIME;
    // Up to `frames` of those, in out_left and out_right from `first` on.
    struct Output {
        std::size_t first = 0;
        std::size_t frames = 0;
    };
    [[nodiscard]] Output take_output(std::size_t frames) noexcept EVENFLOW_REALTIME;

    // ---- Any thread -----------------------------------------------------------

    // Whether a step is left that nobody has begun.
    [[nodiscard]] bool step_left() const noexcept EVENFLOW_REALTIME
    {
        return step_.load(std::memory_order_acquire) == Step::left;
    }
    // Does that step, if there is one.
    void do_step() noexcept EVENFLOW_REALTIME;

private:
    enum class Step : std::uint8_t { none, left, begun };
    std::atomic<Step> step_{Step::none};
    std::size_t step_frames_ = 0;
    bool due_ = false; // the voice's, like all below
    std::size_t aside_first_ = 0;
    std::size_t aside_ = 0;
};

// The stretchers of one track for one pitch setting: one for each voice its
// player can sound at once (the clip playing and three fading out). Made on the UI thread for the
// device's sample rate, and shared by every render graph that plays the track,
// so a voice carried into a newer graph keeps its stretcher. Only the audio
// thread takes and gives back, with which a step that was left is dropped.
class StretcherPool {
public:
    static constexpr std::size_t size = 4;

    explicit StretcherPool(std::uint32_t sample_rate, PitchSetting pitch = {},
                           MakeStretchEngine make_engine = make_rubber_band_engine);
    // Each stretcher points back to its pool, which therefore stays put.
    StretcherPool(const StretcherPool&) = delete;
    StretcherPool& operator=(const StretcherPool&) = delete;

    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return sample_rate_; }
    [[nodiscard]] PitchSetting pitch() const noexcept { return pitch_; }
    // A free stretcher, or nullptr if all are taken.
    [[nodiscard]] Stretcher* take() noexcept EVENFLOW_REALTIME;
    static void give_back(Stretcher* stretcher) noexcept EVENFLOW_REALTIME;

private:
    std::uint32_t sample_rate_;
    PitchSetting pitch_;
    std::array<Stretcher, size> stretchers_;
};

} // namespace evenflow::engine
