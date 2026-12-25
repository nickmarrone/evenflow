// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/quantizer.hpp>

#include <evenflow/engine/cv_note_events.hpp>
#include <evenflow/engine/cv_notes.hpp>
#include <evenflow/engine/modulation.hpp>

#include "setting_limits.hpp"
#include "tool_settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace evenflow::engine {
namespace {

constexpr EffectSetting note(std::string_view key, std::string_view name)
{
    return {.key = key, .name = name, .type = EffectSetting::Type::flag, .initial = 1.0};
}

constexpr std::array<EffectSetting, Quantizer::count> quantizer_settings{{
    detail::volts_input("input", "Input", Quantizer::max_volts),
    detail::volts_input("gate", "Gate", Quantizer::max_volts),
    {.key = "root", .name = "Root", .max = Quantizer::semitones - 1.0},
    {.key = "equal_steps", .name = "Equal Steps", .type = EffectSetting::Type::flag},
    {.key = "steps_per_octave",
     .name = "Steps per Octave",
     .min = Quantizer::min_steps,
     .max = Quantizer::max_steps,
     .initial = 12.0},
    note("note_1", "Root On"),
    note("note_2", "Minor Second"),
    note("note_3", "Second"),
    note("note_4", "Minor Third"),
    note("note_5", "Third"),
    note("note_6", "Fourth"),
    note("note_7", "Tritone"),
    note("note_8", "Fifth"),
    note("note_9", "Minor Sixth"),
    note("note_10", "Sixth"),
    note("note_11", "Minor Seventh"),
    note("note_12", "Seventh"),
}};

// How far beyond the middle between two steps, as a part of what lies between them, the input
// has to get before a new step is taken without a gate: so one that wavers does not chatter.
constexpr double beyond = 0.05;

// What it takes as notes goes on as notes, each on the nearest step: a chord as a chord. So does
// what it makes of the voltage at its input. Its outputs put out that voltage's, or, with
// nothing patched there, the most recent of the notes.
class CvQuantizer final : public detail::CvToolModule, public CvHeldNotes, public CvMakesNotes {
public:
    explicit CvQuantizer(const Quantizer& quantizer)
        : CvToolModule(quantizer, gate_at(Quantizer::gates))
    {}

    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        whole_gate_ =
            std::max<std::int64_t>(1, std::llround(Quantizer::gate_seconds * sample_rate));
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        gate_left_ = std::max<std::int64_t>(0, gate_left_ - stretch.elapsed());
        const bool rescaled = read_scale(stretch);
        const bool by_volts =
            stretch.patched(Quantizer::signal) || stretch.patched(Quantizer::gates);
        if (!by_volts) {
            quiet(own, stretch.frame());
            const bool on = hear(stretch, stretch.last(Quantizer::gate_out) > 0.0);
            if (has_played()) {
                stretch.out(Quantizer::pitch, CvHeldNotes::at().pitch);
                stretch.out(Quantizer::gate_out, on ? cv_gate_volts : 0.0);
                stretch.rest();
                return;
            }
        } else {
            hear_unshown(stretch.frame());
        }
        const double at = stretch.in(Quantizer::signal).from;
        if (stretch.patched(Quantizer::gates)) {
            const CvReading gate = stretch.in(Quantizer::gates);
            if (gate.rose || !known_) {
                take(at);
            }
            if (gate.rose) {
                sound(own, stretch.frame(), step_.volts, usual_velocity);
            } else if (!gate.on) {
                quiet(own, stretch.frame());
            }
            known_ = true;
            struck_ = false;
            gate_left_ = 0;
            stretch.out(Quantizer::pitch, step_.volts);
            stretch.out(Quantizer::gate_out, gate.on ? cv_gate_volts : 0.0);
            stretch.rest();
            return;
        }
        if (!known_) {
            take(at); // where it begins is no new step
            known_ = true;
            if (by_volts) {
                sound(own, stretch.frame(), step_.volts, usual_velocity);
            }
        } else if (!struck_ && (rescaled || at > step_.up || at < step_.down)) {
            const double was = step_.volts;
            take(at);
            if (step_.volts != was) {
                if (by_volts) {
                    sound(own, stretch.frame(), step_.volts, usual_velocity);
                }
                if (gate_left_ > 0) {
                    // Off for no time, so that it is struck again.
                    struck_ = true;
                    stretch.cut(0);
                }
                gate_left_ = whole_gate_;
            }
        } else {
            struck_ = false;
        }
        const bool falls = struck_ && stretch.length() == 0;
        if (!falls) {
            until_it_leaves(stretch);
        }
        stretch.out(Quantizer::pitch, step_.volts);
        stretch.out(Quantizer::gate_out, gate_left_ > 0 && !falls ? cv_gate_volts : 0.0);
        if (gate_left_ == 0) {
            stretch.rest();
        }
    }
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        return next_note();
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvQuantizer&>(previous);
        take_over_notes(was);
        made().take_over_from(was.made());
        sent_ = was.sent_;
        known_ = was.known_;
        step_ = was.step_;
        gate_left_ = was.gate_left_;
        struck_ = was.struck_;
    }

private:
    static constexpr std::size_t own = notes; // beside those it takes, the one from the input
    static constexpr auto usual_velocity = static_cast<std::uint8_t>(CvNotes::usual_velocity);

    void starts(std::int64_t frame, std::uint8_t note, std::uint8_t velocity,
                Volts& volts) noexcept EVENFLOW_REALTIME override
    {
        volts.pitch = nearest(volts.pitch).volts;
        sound(note, frame, volts.pitch, velocity);
    }
    void ends(std::int64_t frame, std::uint8_t note) noexcept EVENFLOW_REALTIME override
    {
        quiet(note, frame);
    }

    // The note that is sent for `of` starts, or ends. Two on one step are one note, which ends
    // with the last of them.
    void sound(std::size_t of, std::int64_t frame, double volts, std::uint8_t velocity) noexcept
        EVENFLOW_REALTIME
    {
        quiet(of, frame);
        if (!sounds(volts)) {
            const auto sounding = static_cast<std::size_t>(
                std::ranges::count_if(sent_, [](const Sent& each) noexcept EVENFLOW_REALTIME {
                    return each.on;
                }));
            if (!made().has_room(sounding + 2)) {
                return;
            }
            made().add({.frame = frame, .pitch = note_of(volts), .velocity = velocity});
        }
        sent_[of] = {.on = true, .volts = volts};
    }
    void quiet(std::size_t of, std::int64_t frame) noexcept EVENFLOW_REALTIME
    {
        if (std::exchange(sent_[of].on, false) && !sounds(sent_[of].volts)) {
            made().add({.frame = frame, .pitch = note_of(sent_[of].volts), .velocity = 0});
        }
    }
    [[nodiscard]] bool sounds(double volts) const noexcept EVENFLOW_REALTIME
    {
        return std::ranges::any_of(sent_, [volts](const Sent& each) noexcept EVENFLOW_REALTIME {
            return each.on && each.volts == volts;
        });
    }
    [[nodiscard]] static double note_of(double volts) noexcept EVENFLOW_REALTIME
    {
        return std::clamp(NoteValueSource::middle_pitch + 12.0 * volts, 0.0,
                          static_cast<double>(notes - 1));
    }

    struct Step {
        double volts = 0.0;
        // Beyond these the input is at another.
        double up = 0.0;
        double down = 0.0;
    };

    // Whether it is another scale than it was.
    bool read_scale(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        const auto was = scale_;
        const std::size_t had = count_;
        const double lay = root_;
        root_ = std::round(value(stretch, Quantizer::from).first) / 12.0;
        count_ = 0;
        const auto all_of = [&](std::size_t steps) noexcept EVENFLOW_REALTIME {
            for (std::size_t n = 0; n < steps; ++n) {
                scale_[count_++] = static_cast<double>(n) / static_cast<double>(steps);
            }
        };
        if (value(stretch, Quantizer::equal).first >= 0.5) {
            all_of(static_cast<std::size_t>(
                std::lround(value(stretch, Quantizer::steps).first)));
        } else {
            for (std::size_t n = 0; n < Quantizer::semitones; ++n) {
                if (value(stretch, Quantizer::notes + n).first >= 0.5) {
                    scale_[count_++] = static_cast<double>(n) / 12.0;
                }
            }
            if (count_ == 0) {
                all_of(Quantizer::semitones);
            }
        }
        return root_ != lay || count_ != had
               || !std::equal(scale_.begin(), scale_.begin() + static_cast<std::ptrdiff_t>(count_),
                              was.begin());
    }

    // The step that is so many above the root, in volts.
    [[nodiscard]] double volts_of(std::int64_t step) const noexcept EVENFLOW_REALTIME
    {
        const auto each = static_cast<std::int64_t>(count_);
        const std::int64_t octave = step >= 0 ? step / each : -((each - 1 - step) / each);
        return root_ + static_cast<double>(octave)
               + scale_[static_cast<std::size_t>(step - octave * each)];
    }

    void take(double volts) noexcept EVENFLOW_REALTIME { step_ = nearest(volts); }
    [[nodiscard]] Step nearest(double volts) const noexcept EVENFLOW_REALTIME
    {
        // From the last one below it, which there is.
        std::int64_t step = (static_cast<std::int64_t>(std::floor(volts - root_)) + 1)
                            * static_cast<std::int64_t>(count_);
        while (volts_of(step) > volts) {
            --step;
        }
        if (volts_of(step + 1) - volts < volts - volts_of(step)) {
            ++step;
        }
        const double at = volts_of(step);
        const double above = volts_of(step + 1) - at;
        const double below = at - volts_of(step - 1);
        return {.volts = at,
                .up = at + (0.5 + beyond) * above,
                .down = at - (0.5 + beyond) * below};
    }

    // Ends the stretch where the input gets to another step, or the gate goes off.
    void until_it_leaves(CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        stretch.lengthen();
        const CvReading in = stretch.in(Quantizer::signal);
        const double edge = in.to > in.from ? step_.up : step_.down;
        if (in.to != in.from && (in.to > in.from ? in.to > edge : in.to < edge)) {
            const double part = (edge - in.from) / (in.to - in.from);
            stretch.cut(1 + static_cast<std::int64_t>(
                                std::max(0.0, part * static_cast<double>(stretch.length()))));
        }
        if (gate_left_ > 0) {
            stretch.cut(gate_left_);
        }
    }

    std::array<double, Quantizer::max_steps> scale_{}; // from the root up, in volts
    std::size_t count_ = 0;
    double root_ = 0.0; // in volts
    struct Sent {
        bool on = false;
        double volts = 0.0;
    };
    std::array<Sent, notes + 1> sent_{};
    bool known_ = false;
    Step step_{};
    std::int64_t whole_gate_ = 1;
    std::int64_t gate_left_ = 0;
    bool struck_ = false; // it has fallen for no time, and is on again on this frame
};

} // namespace

void check_settings(const Quantizer& quantizer)
{
    detail::check_for_project(quantizer);
}

std::span<const EffectSetting> Quantizer::settings() const noexcept
{
    return quantizer_settings;
}

std::string Quantizer::output_name(std::size_t output) const
{
    constexpr std::array<const char*, outputs> names{"Pitch", "Gate"};
    return output < names.size() ? names[output] : "";
}

std::unique_ptr<CvModule> Quantizer::module(std::uint64_t /*seed*/) const
{
    return std::make_unique<CvQuantizer>(*this);
}

} // namespace evenflow::engine
