// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/div_mult.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, div_mult_mode_words.size()> mode_choices{{
    {.word = "divide", .name = "Div"},
    {.word = "multiply", .name = "Mult"},
}};
constexpr std::array<EffectSetting, DivMult::count> all_settings{{
    detail::gate_input("gate", "Gate", DivMult::max_volts),
    detail::gate_input("reset", "Reset", DivMult::max_volts),
    {.key = "mode",
     .name = "Mode",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(mode_choices.size() - 1),
     .choices = mode_choices},
    {.key = "by",
     .name = "By",
     .min = DivMult::min_by,
     .max = DivMult::max_by,
     .initial = DivMult::min_by},
    {.key = "shift", .name = "Shift", .max = DivMult::max_by - 1},
    {.key = "length",
     .name = "Length",
     .min = DivMult::min_length,
     .initial = 0.5,
     .decimals = 2,
     .share = true},
}};

class CvDivMult final : public detail::CvKindModule {
public:
    explicit CvDivMult(const DivMult& div_mult) : CvKindModule(div_mult, detail::all_gates) {}

    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        const std::int64_t frame = stretch.frame();
        // On one frame the reset comes first, so that the gate is the first one after it.
        if (stretch.in(DivMult::restarts).rose) {
            counted_ = 0;
            next_ = parts_;
        }
        const CvReading gate = stretch.in(DivMult::gates);
        if (value(stretch, DivMult::does).first < 0.5) {
            divide(stretch, gate);
        } else {
            multiply(stretch, gate);
        }
        if (gate.rose) {
            last_ = frame;
            ++counted_;
        }
        const std::int64_t change = changes_at();
        if (std::exchange(falls_, false)) {
            stretch.cut(0);
            stretch.out(0, 0.0);
            return;
        }
        if (change != never) {
            stretch.cut(std::max<std::int64_t>(1, change - frame));
        }
        stretch.out(0, on_ ? cv_gate_volts : 0.0);
        stretch.rest();
    }
    // Where one of those it makes itself begins or ends.
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        return changes_at();
    }
    [[nodiscard]] bool begins_anew() noexcept EVENFLOW_REALTIME override
    {
        counted_ = 0;
        last_ = 0;
        next_ = parts_;
        ends_ = never;
        passes_ = false;
        on_ = false;
        falls_ = false;
        return true;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvDivMult&>(previous);
        counted_ = was.counted_;
        last_ = was.last_;
        start_ = was.start_;
        apart_ = was.apart_;
        parts_ = was.parts_;
        next_ = was.next_;
        ends_ = was.ends_;
        passes_ = was.passes_;
        on_ = was.on_;
        falls_ = was.falls_;
    }

private:
    void divide(const CvStretch& stretch, const CvReading& gate) noexcept EVENFLOW_REALTIME
    {
        if (gate.rose) {
            const std::int64_t by = std::llround(value(stretch, DivMult::by_much).first);
            const std::int64_t shift = std::llround(value(stretch, DivMult::later).first);
            passes_ = counted_ >= shift && (counted_ - shift) % by == 0;
        }
        next_ = parts_; // nothing is left of multiplying
        ends_ = never;
        on_ = gate.on && passes_;
    }

    void multiply(const CvStretch& stretch, const CvReading& gate) noexcept EVENFLOW_REALTIME
    {
        const std::int64_t frame = stretch.frame();
        if (gate.rose) {
            passes_ = counted_ == 0;
            if (!passes_) {
                start_ = frame;
                parts_ = std::llround(value(stretch, DivMult::by_much).first);
                apart_ = static_cast<double>(frame - last_) / static_cast<double>(parts_);
                next_ = 0;
            }
        }
        if (passes_) {
            ends_ = never;
            on_ = gate.on;
            return;
        }
        const bool was_on = on_;
        if (frame >= ends_) {
            ends_ = never;
            on_ = false;
        }
        if (next_ < parts_ && frame >= start_of(next_)) {
            falls_ = was_on;
            // Those that would be nearer than a frame are one.
            while (next_ < parts_ && frame >= start_of(next_)) {
                ++next_;
            }
            on_ = true;
            const double length = value(stretch, DivMult::long_for).first;
            // One that is as long as can be lasts until the next, which strikes it again.
            ends_ = frame + std::max<std::int64_t>(1, std::llround(length * apart_));
            if (next_ < parts_) {
                ends_ = std::min(ends_, start_of(next_));
            }
        }
    }

    [[nodiscard]] std::int64_t start_of(std::int64_t part) const noexcept EVENFLOW_REALTIME
    {
        return start_ + std::llround(static_cast<double>(part) * apart_);
    }
    [[nodiscard]] std::int64_t changes_at() const noexcept EVENFLOW_REALTIME
    {
        return std::min(ends_, next_ < parts_ ? start_of(next_) : never);
    }

    std::int64_t counted_ = 0; // gates since the reset
    std::int64_t last_ = 0;    // the frame of the last one
    // Multiplying: from where, how many frames from one to the next, and which is next.
    std::int64_t start_ = 0;
    double apart_ = 0.0;
    std::int64_t parts_ = 0;
    std::int64_t next_ = 0;
    std::int64_t ends_ = never; // the frame where the one that is on does
    bool passes_ = false;       // the last that came in goes through as it is
    bool on_ = false;
    bool falls_ = false; // for no time, to be struck again
};

} // namespace

void check_settings(const DivMult& div_mult)
{
    detail::check_for_project(div_mult);
}

std::span<const EffectSetting> DivMult::settings() const noexcept
{
    return all_settings;
}

std::unique_ptr<CvModule> DivMult::module(const ModuleMaking& /*making*/) const
{
    return std::make_unique<CvDivMult>(*this);
}

} // namespace evenflow::engine
