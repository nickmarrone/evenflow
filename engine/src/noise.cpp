// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/noise.hpp>

#include <evenflow/engine/lfo.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, noise_colour_words.size()> colour_choices{{
    {.word = "white", .name = "White"},
    {.word = "pink", .name = "Pink"},
    {.word = "brown", .name = "Brown"},
    {.word = "blue", .name = "Blue"},
}};
constexpr std::array<EffectSetting, Noise::count> all_settings{{
    {.key = "noise_colour",
     .name = "Color",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(colour_choices.size() - 1),
     .choices = colour_choices},
}};

// Pink noise as a sum of random values, each held twice as long as the one before: the place says
// which they are, so no more than two of them change on a frame. The slowest lasts 5 s at 48 kHz.
class PinkNoise {
public:
    explicit PinkNoise(std::uint64_t seed) noexcept : seed_(seed) {}

    // From -1 to +1, and hardly ever near the ends.
    [[nodiscard]] double at(std::uint64_t place) noexcept EVENFLOW_REALTIME
    {
        if (place != at_) {
            const std::uint64_t changed = at_ == nowhere ? nowhere : place ^ at_;
            for (std::size_t n = 0; n < held_.size() && changed >> n != 0; ++n) {
                held_[n] = random_value(seed_ + n + 1, place >> n);
            }
            at_ = place;
        }
        double sum = 0.0;
        for (const double held : held_) {
            sum += held;
        }
        return sum / static_cast<double>(held_.size());
    }

private:
    static constexpr std::uint64_t nowhere = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t seed_;
    std::uint64_t at_ = nowhere;
    std::array<double, 18> held_{};
};

class CvNoise final : public detail::CvKindModule {
public:
    CvNoise(const Noise& noise, std::uint64_t seed) : CvKindModule(noise), seed_(seed), pink_(seed)
    {}

    [[nodiscard]] CvPorts ports() const noexcept override
    {
        CvPorts all = CvKindModule::ports();
        all.every_frame = true;
        return all;
    }
    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        keeps_ = std::exp(-2.0 * std::numbers::pi * brown_from_hz / sample_rate);
        // As loud as it is at any sample rate.
        adds_ = brown_loudness * std::sqrt(3.0 * (1.0 - keeps_ * keeps_));
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        if (stretch.time().starts && started_ != stretch.frame()) {
            started_ = stretch.frame();
            place_ = 0;
            brown_ = 0.0;
        } else {
            place_ += static_cast<std::uint64_t>(stretch.elapsed());
        }
        const auto colour =
            static_cast<NoiseColour>(std::lround(value(stretch, Noise::of_colour).first));
        // From any other it starts at the middle.
        brown_ = colour == NoiseColour::brown
                     ? std::clamp(keeps_ * brown_ + adds_ * random_value(seed_, place_), -1.0, 1.0)
                     : 0.0;
        stretch.cut(1);
        stretch.out(0, cv_bipolar.high * std::clamp(of(colour), -1.0, 1.0));
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvNoise&>(previous);
        place_ = was.place_;
        started_ = was.started_;
        brown_ = was.brown_;
    }

private:
    // So loud that hardly anything is cut off at the ends.
    static constexpr double pink_loudness = 2.5;
    static constexpr double blue_loudness = 5.0;
    static constexpr double brown_loudness = 0.33;
    static constexpr double brown_from_hz = 0.5; // below that it is as strong as at that

    [[nodiscard]] double of(NoiseColour colour) noexcept EVENFLOW_REALTIME
    {
        switch (colour) {
        case NoiseColour::pink: return pink_loudness * pink_.at(place_);
        case NoiseColour::brown: return brown_;
        case NoiseColour::blue: {
            // What pink noise changes by from one frame to the next.
            const double before = pink_.at(place_);
            return blue_loudness * (pink_.at(place_ + 1) - before);
        }
        case NoiseColour::white: break;
        }
        return random_value(seed_, place_);
    }

    std::uint64_t seed_;
    PinkNoise pink_;
    double keeps_ = 0.0;
    double adds_ = 0.0;
    double brown_ = 0.0;
    std::uint64_t place_ = 0;      // in frames since the start
    std::int64_t started_ = never; // the frame of that
};

} // namespace

void check_settings(const Noise& noise)
{
    detail::check_for_project(noise);
}

std::span<const EffectSetting> Noise::settings() const noexcept
{
    return all_settings;
}

std::unique_ptr<CvModule> Noise::module(const ModuleMaking& making) const
{
    return std::make_unique<CvNoise>(*this, detail::seed_for(making.seed, sequence));
}

} // namespace evenflow::engine
