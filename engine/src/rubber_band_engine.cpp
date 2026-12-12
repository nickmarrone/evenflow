// SPDX-License-Identifier: AGPL-3.0-or-later

#include "stretch_engine.hpp"

#include <rubberband/RubberBandStretcher.h>

#include <algorithm>
#include <vector>

namespace evenflow::engine {
namespace {

using RubberBand::RubberBandStretcher;

// Rubber Band's real-time mode is RT-safe as long as no push is larger than
// the most it was told to expect (setMaxProcessSize()). The R3 ("finer")
// engine with its standard window is its best quality; one thread, since the
// audio thread already runs the graph; the channels are stretched together,
// keeping a mix's stereo image.
class RubberBandEngine final : public StretchEngine {
public:
    RubberBandEngine(std::uint32_t sample_rate, PitchSetting pitch)
        : stretcher_(sample_rate, 2,
                     RubberBandStretcher::OptionProcessRealTime
                         | RubberBandStretcher::OptionEngineFiner
                         | RubberBandStretcher::OptionThreadingNever
                         | RubberBandStretcher::OptionChannelsTogether
                         | (pitch.preserve_formants ? RubberBandStretcher::OptionFormantPreserved
                                                    : RubberBandStretcher::OptionFormantShifted))
    {
        stretcher_.setMaxProcessSize(max_push);
        if (pitch.scale != 1.0) {
            stretcher_.setPitchScale(pitch.scale);
            warm_up(pitch.scale);
        }
    }

    void reset() noexcept EVENFLOW_REALTIME override { stretcher_.reset(); }

    void set_ratio(double ratio) noexcept EVENFLOW_REALTIME override
    {
        stretcher_.setTimeRatio(ratio);
    }

    std::size_t start_pad() const noexcept EVENFLOW_REALTIME override
    {
        return stretcher_.getPreferredStartPad();
    }

    std::size_t start_delay() const noexcept EVENFLOW_REALTIME override
    {
        return stretcher_.getStartDelay();
    }

    std::size_t wanted() const noexcept EVENFLOW_REALTIME override
    {
        return stretcher_.getSamplesRequired();
    }

    void push(const float* left, const float* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME override
    {
        const float* const channels[2] = {left, right};
        stretcher_.process(channels, frames, false);
    }

    std::size_t available() const noexcept EVENFLOW_REALTIME override
    {
        const int ready = stretcher_.available();
        return ready > 0 ? static_cast<std::size_t>(ready) : 0;
    }

    std::size_t pull(float* left, float* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME override
    {
        // Asked for more than is ready, Rubber Band writes a warning: I/O on
        // the audio thread (RT-1).
        float* const channels[2] = {left, right};
        return stretcher_.retrieve(channels, std::min(frames, available()));
    }

private:
    // Runs `frames` frames of silence through, taking what comes out.
    void run_silence(std::size_t frames)
    {
        std::vector<float> silence(max_push, 0.0f);
        std::vector<float> out(max_push, 0.0f);
        while (frames > 0) {
            const std::size_t count = std::min(frames, max_push);
            const float* const input[2] = {silence.data(), silence.data()};
            stretcher_.process(input, count, false);
            float* const output[2] = {out.data(), out.data()};
            for (int ready = stretcher_.available(); ready > 0;
                 ready = stretcher_.available()) {
                stretcher_.retrieve(output, std::min<std::size_t>(max_push,
                                                                  static_cast<std::size_t>(ready)));
            }
            frames -= count;
        }
    }

    // Rubber Band's resampler makes what a pitch needs (filters, buffers) when
    // it first runs, when the pitch changes and again after every reset(). It
    // reuses what it holds, without allocating, only when the buffer it is
    // reusing is as big as the one it needs, and the buffers only grow as the
    // pitch changes. So it is run at a pitch well above this one first (which
    // needs the bigger buffer), then at this one, then reset with silence run
    // through after each: the audio thread's first window after a reset()
    // then allocates nothing (RT-1).
    void warm_up(double scale)
    {
        const std::size_t frames = 4 * stretcher_.getPreferredStartPad() + max_push;
        stretcher_.setPitchScale(std::max(2.0 * scale, 2.0));
        run_silence(frames);
        stretcher_.setPitchScale(scale);
        run_silence(frames);
        for (int pass = 0; pass < 2; ++pass) {
            stretcher_.reset();
            run_silence(frames);
        }
        stretcher_.reset();
    }

    RubberBandStretcher stretcher_;
};

} // namespace

std::unique_ptr<StretchEngine> make_rubber_band_engine(std::uint32_t sample_rate,
                                                       PitchSetting pitch)
{
    return std::make_unique<RubberBandEngine>(sample_rate, pitch);
}

StretcherPool::StretcherPool(std::uint32_t sample_rate, PitchSetting pitch)
    : sample_rate_(sample_rate), pitch_(pitch)
{
    for (Stretcher& stretcher : stretchers_) {
        stretcher.engine = make_rubber_band_engine(sample_rate, pitch);
        stretcher.in_left.assign(StretchEngine::max_push, 0.0f);
        stretcher.in_right.assign(StretchEngine::max_push, 0.0f);
        stretcher.out_left.assign(StretchEngine::max_push, 0.0f);
        stretcher.out_right.assign(StretchEngine::max_push, 0.0f);
        stretcher.pool = this;
    }
}

Stretcher* StretcherPool::take() noexcept EVENFLOW_REALTIME
{
    for (Stretcher& stretcher : stretchers_) {
        if (!stretcher.taken) {
            stretcher.taken = true;
            return &stretcher;
        }
    }
    return nullptr;
}

void StretcherPool::give_back(Stretcher* stretcher) noexcept EVENFLOW_REALTIME
{
    if (stretcher != nullptr) {
        stretcher->taken = false;
    }
}

} // namespace evenflow::engine
