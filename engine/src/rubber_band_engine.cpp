// SPDX-License-Identifier: AGPL-3.0-or-later

#include "stretch_engine.hpp"

#include <rubberband/RubberBandStretcher.h>

#include <algorithm>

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
    explicit RubberBandEngine(std::uint32_t sample_rate)
        : stretcher_(sample_rate, 2,
                     RubberBandStretcher::OptionProcessRealTime
                         | RubberBandStretcher::OptionEngineFiner
                         | RubberBandStretcher::OptionThreadingNever
                         | RubberBandStretcher::OptionChannelsTogether)
    {
        stretcher_.setMaxProcessSize(max_push);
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
    RubberBandStretcher stretcher_;
};

} // namespace

std::unique_ptr<StretchEngine> make_rubber_band_engine(std::uint32_t sample_rate)
{
    return std::make_unique<RubberBandEngine>(sample_rate);
}

StretcherPool::StretcherPool(std::uint32_t sample_rate) : sample_rate_(sample_rate)
{
    for (Stretcher& stretcher : stretchers_) {
        stretcher.engine = make_rubber_band_engine(sample_rate);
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
