// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the effects that distort share (FX-9): they run at some times the sample rate, chosen by
// Quality, and their Mix, neutral setting and latency.
//
// What a `Shape` does to the sound:
//   static constexpr EffectKind kind; and the places of its settings `quality` and `mix`
//   Shape(double sample_rate, std::size_t times)
//   void begin(Settings, std::size_t n): a frame of the device's, its settings
//   double next(std::size_t side, double x): one of `times` samples of it
//   double after(std::size_t side, double x): the frame that comes of them
//   void rest(): everything in it is silent
// It is made by the UI thread, once for each quality.

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/mixer.hpp>

#include "oversampler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

template <typename Shape>
class OversampledEffect final : public BuiltInEffect {
public:
    OversampledEffect(double sample_rate, std::span<const double> settings)
        : fade_frames_(std::max<std::size_t>(
              1, static_cast<std::size_t>(std::lround(sample_rate * 0.01))))
    {
        std::size_t longest = 0;
        for (std::size_t n = 0; n < paths_.size(); ++n) {
            paths_[n] = std::make_unique<Path>(sample_rate, n);
            longest = std::max(longest, paths_[n]->latency());
        }
        ring_.assign(longest + 1, {});
        quiet_ = 0;
        if (settings.size() > Shape::quality) {
            now_ = place_of(settings[Shape::quality]);
        }
        reset();
    }

    void process(Settings settings, const ModulationTime& /*time*/, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override
    {
        if (frames == 0) {
            return;
        }
        aim_quality(settings[Shape::quality].at(0));
        started_ = true;
        rested_ = false;
        double peak = 0.0;
        for (std::size_t n = 0; n < frames; ++n) {
            const Frame in{left[n], right[n]};
            peak = std::max({peak, std::abs(in[0]), std::abs(in[1])});
            quiet_ = in[0] == 0.0 && in[1] == 0.0 ? quiet_ + 1 : 0;
            at_ = at_ + 1 == ring_.size() ? 0 : at_ + 1;
            ring_[at_] = in;
            const double mix = std::clamp(settings[Shape::mix].at(n) * 0.01, 0.0, 1.0);
            Path& path = *paths_[now_];
            // Out of neutral it is mixed in once it is filled with the sound.
            const bool fills = mix != 0.0 && n + played_ != 0 && neutral_.value() >= 1.0
                               && filled_ <= path.latency();
            filled_ = fills ? filled_ + 1 : filled_;
            neutral_.set_target(mix == 0.0 || fills ? 1.0 : 0.0, fade_frames_);
            const double neutral = neutral_.next();

            Frame out{};
            if (neutral < 1.0 || fills || waits_ + fade_left_ != 0) {
                out = path.next(settings, n, in, mix, ago(path.latency()));
            } else if (!path.rested) {
                path.rest();
                filled_ = 0;
            }
            Frame dry = ago(path.latency());
            if (waits_ + fade_left_ != 0) {
                Path& former = *paths_[former_];
                const Frame before = former.next(settings, n, in, mix, ago(former.latency()));
                const Frame dry_before = ago(former.latency());
                double share = 1.0; // until the new one is filled with the sound
                if (waits_ != 0) {
                    --waits_;
                } else {
                    share = static_cast<double>(--fade_left_)
                            / static_cast<double>(fade_frames_);
                }
                for (std::size_t side = 0; side < 2; ++side) {
                    out[side] += share * (before[side] - out[side]);
                    dry[side] += share * (dry_before[side] - dry[side]);
                }
                if (fade_left_ == 0) {
                    former.rest();
                }
            }
            if (neutral >= 1.0) {
                out = dry;
            } else if (neutral > 0.0) {
                for (std::size_t side = 0; side < 2; ++side) {
                    out[side] += neutral * (dry[side] - out[side]);
                }
            }
            loud_ = std::max({std::abs(out[0]), std::abs(out[1]), loud_ * 0.99});
            left[n] = out[0];
            right[n] = out[1];
        }
        played_ = 1;
        reading_ = {.input_db = peak > 0.0 ? 20.0 * std::log10(peak)
                                          : -std::numeric_limits<double>::infinity()};
    }

    void skip(Settings settings, const ModulationTime& /*time*/,
              std::size_t frames) noexcept EVENFLOW_REALTIME override
    {
        if (frames == 0) {
            return;
        }
        rest_all();
        reading_ = {};
        now_ = place_of(settings[Shape::quality].at(frames - 1));
        neutral_.set_target(settings[Shape::mix].at(frames - 1) <= 0.0 ? 1.0 : 0.0, 0);
    }

    // How loud it comes in, for the dot on its curve (UI-163).
    [[nodiscard]] std::optional<EffectReading> reading() const noexcept EVENFLOW_REALTIME override
    {
        return reading_;
    }

    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override
    {
        return !rested_ && (quiet_ < 2 * ring_.size() || loud_ > 1.0e-6);
    }

    void reset() noexcept EVENFLOW_REALTIME override
    {
        rested_ = false;
        rest_all();
        neutral_ = {};
        reading_ = {};
        played_ = 0;
        started_ = false;
    }

    [[nodiscard]] std::size_t latency() const noexcept override
    {
        return paths_[now_]->latency();
    }
    [[nodiscard]] std::size_t fills_in() const noexcept override
    {
        return 2 * latency();
    }

private:
    using Frame = std::array<double, 2>;

    struct Path {
        Path(double sample_rate, std::size_t quality)
            : live(quality == EffectQuality::live),
              wet{Oversampler(EffectQuality::doublings[quality], live),
                  Oversampler(EffectQuality::doublings[quality], live)},
              dry{Oversampler(EffectQuality::doublings[quality], live),
                  Oversampler(EffectQuality::doublings[quality], live)},
              shape(sample_rate, wet[0].times())
        {
        }

        [[nodiscard]] std::size_t latency() const noexcept { return wet[0].latency(); }

        [[nodiscard]] Frame next(Settings settings, std::size_t n, const Frame& in, double mix,
                                 Frame late) noexcept EVENFLOW_REALTIME
        {
            rested = false;
            shape.begin(settings, n);
            const std::size_t times = wet[0].times();
            Frame out{};
            for (std::size_t side = 0; side < 2; ++side) {
                std::array<double, Oversampler::most> samples{};
                wet[side].up(in[side], samples);
                if (live) { // its highs are late too, and so are to be those mixed with it
                    late[side] = dry[side].down(samples);
                }
                for (std::size_t each = 0; each < times; ++each) {
                    samples[each] = shape.next(side, samples[each]);
                }
                const double shaped = shape.after(side, wet[side].down(samples));
                out[side] = mix == 1.0 ? shaped : late[side] + mix * (shaped - late[side]);
            }
            return out;
        }

        void rest() noexcept EVENFLOW_REALTIME
        {
            for (std::size_t side = 0; side < 2; ++side) {
                wet[side].reset();
                dry[side].reset();
            }
            shape.rest();
            rested = true;
        }

        bool live;
        std::array<Oversampler, 2> wet;
        std::array<Oversampler, 2> dry;
        Shape shape;
        bool rested = false;
    };

    [[nodiscard]] static std::size_t place_of(double value) noexcept EVENFLOW_REALTIME
    {
        return static_cast<std::size_t>(
            std::clamp(std::round(value), 0.0, static_cast<double>(EffectQuality::count - 1)));
    }
    void aim_quality(double value) noexcept EVENFLOW_REALTIME
    {
        const std::size_t wanted = place_of(value);
        if (wanted == now_ || waits_ + fade_left_ != 0) {
            return; // one at a time
        }
        former_ = now_;
        now_ = wanted;
        if (started_) {
            waits_ = paths_[now_]->latency() + 1;
            fade_left_ = fade_frames_;
        }
    }
    [[nodiscard]] const Frame& ago(std::size_t frames) const noexcept EVENFLOW_REALTIME
    {
        return ring_[at_ >= frames ? at_ - frames : at_ + ring_.size() - frames];
    }
    void rest_all() noexcept EVENFLOW_REALTIME
    {
        if (rested_) {
            return;
        }
        for (const auto& path : paths_) {
            path->rest();
        }
        std::ranges::fill(ring_, Frame{});
        waits_ = fade_left_ = 0;
        filled_ = 0;
        loud_ = 0.0;
        rested_ = true;
    }

    std::size_t fade_frames_;
    std::array<std::unique_ptr<Path>, EffectQuality::count> paths_{};
    std::vector<Frame> ring_{}; // the last of the input
    std::size_t at_ = 0;
    std::size_t quiet_ = 0; // for how many frames nothing has come in
    double loud_ = 0.0;     // the last of the output, falling
    std::size_t now_ = EffectQuality::four_times;
    std::size_t former_ = EffectQuality::four_times;
    std::size_t waits_ = 0; // until another quality has the sound, and then over to it
    std::size_t fade_left_ = 0;
    std::size_t filled_ = 0; // for how many frames it has had the sound, unheard
    std::size_t played_ = 0; // 0 until its first block is over
    bool started_ = false;
    bool rested_ = false;
    GainRamp neutral_{};
    EffectReading reading_{};
};

} // namespace evenflow::engine
