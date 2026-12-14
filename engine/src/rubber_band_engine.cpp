// SPDX-License-Identifier: AGPL-3.0-or-later

#include "stretch_engine.hpp"

#include <rubberband/RubberBandStretcher.h>

#include <algorithm>
#include <exception>
#include <thread>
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
    // Feeds silence until the first output of a window comes out, then takes
    // it: as little as makes the resampler run once.
    void run_window()
    {
        std::vector<float> silence(max_push, 0.0f);
        std::vector<float> out(max_push, 0.0f);
        for (int round = 0; round < 64 && stretcher_.available() <= 0; ++round) {
            const auto wanted = std::max<std::size_t>(stretcher_.getSamplesRequired(), 1);
            const std::size_t count = std::min(wanted, max_push);
            const float* const input[2] = {silence.data(), silence.data()};
            stretcher_.process(input, count, false);
        }
        float* const output[2] = {out.data(), out.data()};
        for (int ready = stretcher_.available(); ready > 0; ready = stretcher_.available()) {
            stretcher_.retrieve(output,
                                std::min<std::size_t>(max_push, static_cast<std::size_t>(ready)));
        }
    }

    // Rubber Band's resampler makes what a pitch needs (buffers, tables) when
    // it first runs, when the pitch changes and again after every reset(). It
    // reuses what it holds, without allocating, only when the buffer it is
    // reusing is as big as the one it needs, and the buffers only grow as the
    // pitch changes. So it is run at a pitch a quarter above this one first
    // (which needs the bigger buffer), then at this one, then reset with a
    // window run through, twice: the audio thread's first window after a
    // reset() then allocates nothing (RT-1). Each run is one window, since
    // the resampler's cost at a high pitch is its long filters.
    void warm_up(double scale)
    {
        stretcher_.setPitchScale(std::max(1.25 * scale, 1.25));
        run_window();
        stretcher_.setPitchScale(scale);
        run_window();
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

StretcherPool::StretcherPool(std::uint32_t sample_rate, PitchSetting pitch,
                             MakeStretchEngine make_engine)
    : sample_rate_(sample_rate), pitch_(pitch)
{
    const auto make = [&](Stretcher& stretcher) {
        stretcher.engine = make_engine(sample_rate, pitch);
        stretcher.in_left.assign(StretchEngine::max_push, 0.0f);
        stretcher.in_right.assign(StretchEngine::max_push, 0.0f);
        stretcher.out_left.assign(StretchEngine::max_push, 0.0f);
        stretcher.out_right.assign(StretchEngine::max_push, 0.0f);
        stretcher.pool = this;
    };
    if (pitch.scale == 1.0) {
        for (Stretcher& stretcher : stretchers_) {
            make(stretcher);
        }
        return;
    }
    // A pitch other than 1 makes each engine warm up, which takes tens of
    // milliseconds at a high pitch (AUD-43), and they are independent: the
    // UI thread, which this runs on, waits for the slowest rather than the
    // sum.
    std::vector<std::thread> helpers;
    std::vector<std::exception_ptr> failures(size);
    helpers.reserve(size - 1);
    for (std::size_t n = 1; n < size; ++n) {
        helpers.emplace_back([&make, &failures, this, n] {
            try {
                make(stretchers_[n]);
            } catch (...) {
                failures[n] = std::current_exception();
            }
        });
    }
    try {
        make(stretchers_[0]);
    } catch (...) {
        failures[0] = std::current_exception();
    }
    for (std::thread& helper : helpers) {
        helper.join();
    }
    for (const std::exception_ptr& failure : failures) {
        if (failure) {
            std::rethrow_exception(failure);
        }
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
        stretcher->drop_step();
        stretcher->taken = false;
    }
}

} // namespace evenflow::engine
