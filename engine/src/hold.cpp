// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/hold.hpp>

#include <evenflow/engine/lfo.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, hold_mode_words.size()> mode_choices{{
    {.word = "sample", .name = "Sample"},
    {.word = "track", .name = "Track"},
}};

constexpr std::array<EffectSetting, Hold::count> hold_settings{{
    detail::volts_input("input", "Input", Hold::max_volts),
    detail::gate_input("gate", "Gate", Hold::max_volts),
    {.key = "mode",
     .name = "Mode",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(mode_choices.size() - 1),
     .choices = mode_choices},
    detail::time_setting("glide_s", "Glide", Hold::max_glide),
}};

class CvHold final : public detail::CvKindModule {
public:
    CvHold(const Hold& hold, std::uint64_t seed)
        : CvKindModule(hold, detail::gate_at(Hold::gates)), seed_(detail::seed_for(seed, hold.sequence))
    {}

    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        sample_rate_ = sample_rate;
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        if (stretch.time().starts && started_ != stretch.frame()) {
            started_ = stretch.frame();
            drawn_ = 0;
        }
        left_ = std::max<std::int64_t>(0, left_ - stretch.elapsed());
        const CvReading gate = stretch.in(Hold::gates);
        const bool tracks = static_cast<HoldMode>(value(stretch, Hold::how).first)
                            == HoldMode::track;
        const bool follows = tracks && gate.on;
        if (follows) {
            if (!follows_) {
                go_to(stretch, stretch.in(Hold::signal).from);
            }
        } else if (follows_) {
            // Where it had got to, not what the input goes on to on this frame.
            held_ = stretch.last(0);
            left_ = 0;
        } else if (!tracks && gate.rose) {
            held_ = stretch.patched(Hold::signal)
                        ? stretch.in(Hold::signal).from
                        : cv_bipolar.high * random_value(seed_, drawn_++);
            go_to(stretch, held_);
        }
        follows_ = follows;

        stretch.lengthen();
        if (left_ > 0) {
            stretch.cut(left_);
        }
        const CvReading in = stretch.in(Hold::signal);
        const double from = follows ? in.from : held_;
        const double to = follows ? in.to : held_;
        const auto still_away = [&](std::int64_t frames) noexcept EVENFLOW_REALTIME {
            return left_ > 0 ? away_ * static_cast<double>(std::max<std::int64_t>(0, left_ - frames))
                                   / static_cast<double>(glide_)
                             : 0.0;
        };
        stretch.out(0, from + still_away(0), to + still_away(stretch.length()));
        if (left_ == 0) {
            stretch.rest();
        }
    }
    [[nodiscard]] bool begins_anew() noexcept EVENFLOW_REALTIME override
    {
        held_ = 0.0;
        follows_ = false;
        left_ = 0;
        return true;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvHold&>(previous);
        started_ = was.started_;
        drawn_ = was.drawn_;
        held_ = was.held_;
        follows_ = was.follows_;
        away_ = was.away_;
        glide_ = was.glide_;
        left_ = was.left_;
    }

private:
    // From where the output is, over the glide.
    void go_to(const CvStretch& stretch, double to) noexcept EVENFLOW_REALTIME
    {
        glide_ = std::llround(value(stretch, Hold::glides).first * sample_rate_);
        left_ = glide_;
        away_ = stretch.last(0) - to;
    }

    double sample_rate_ = 48000.0;
    std::uint64_t seed_;
    std::uint64_t drawn_ = 0;      // random values since the start
    std::int64_t started_ = never; // the frame of that
    double held_ = 0.0;
    bool follows_ = false;
    // How far the output was from where it goes, the frames for that, and those left.
    double away_ = 0.0;
    std::int64_t glide_ = 0;
    std::int64_t left_ = 0;
};

} // namespace

void check_settings(const Hold& hold)
{
    detail::check_for_project(hold);
}

std::span<const EffectSetting> Hold::settings() const noexcept
{
    return hold_settings;
}

std::unique_ptr<CvModule> Hold::module(const ModuleMaking& making) const
{
    return std::make_unique<CvHold>(*this, making.seed);
}

} // namespace evenflow::engine
