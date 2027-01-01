// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/quantizer.hpp>

#include <evenflow/engine/cv_note_events.hpp>
#include <evenflow/engine/cv_notes.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/tuning.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::engine {
namespace {

constexpr EffectSetting note(std::string_view key, std::string_view name)
{
    return {.key = key, .name = name, .type = EffectSetting::Type::flag, .initial = 1.0};
}

constexpr std::array<EffectSetting, Quantizer::count> quantizer_settings{{
    detail::volts_input("input", "Input", Quantizer::max_volts),
    detail::gate_input("gate", "Gate", Quantizer::max_volts),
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
    {.key = "by_tuning", .name = "By Tuning", .type = EffectSetting::Type::flag},
}};

// How far beyond the middle between two steps, as a part of what lies between them, the input
// has to get before a new step is taken without a gate: so one that wavers does not chatter.
constexpr double beyond = 0.05;

// What it takes as notes goes on as notes, each on the nearest step: a chord as a chord. So does
// what it makes of the voltage at its input. Its outputs put out that voltage's, or, with
// nothing patched there, the most recent of the notes.
class CvQuantizer final : public detail::CvKindModule, public CvHeldNotes, public CvMakesNotes {
public:
    CvQuantizer(const Quantizer& quantizer, const Tuning* tuning)
        : CvKindModule(quantizer, detail::gate_at(Quantizer::gates))
    {
        for (std::size_t key = 0; key < Tuning::keys; ++key) {
            const auto pitch = static_cast<std::uint8_t>(key);
            if (tuning == nullptr || tuning->plays(pitch)) {
                const double note = static_cast<double>(key) - NoteValueSource::middle_pitch;
                const double off = tuning != nullptr ? tuning->offset(pitch) : 0.0;
                tuned_[tuned_count_++] = {.volts = (note + off) / 12.0, .note = note / 12.0};
            }
        }
        std::sort(tuned_.begin(), tuned_.begin() + static_cast<std::ptrdiff_t>(tuned_count_),
                  [](const Degree& a, const Degree& b) { return a.volts < b.volts; });
    }

    [[nodiscard]] CvLinks links() noexcept override { return {.hears = this, .sends = &made()}; }
    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        pulse_.prepare(sample_rate);
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        pulse_.go_on(stretch);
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
                sound(own, stretch.frame(), step_.note, usual_velocity);
            } else if (!gate.on) {
                quiet(own, stretch.frame());
            }
            known_ = true;
            stretch.out(Quantizer::pitch, step_.volts);
            stretch.out(Quantizer::gate_out, gate.on ? cv_gate_volts : 0.0);
            stretch.rest();
            return;
        }
        if (!known_) {
            take(at); // where it begins is no new step
            known_ = true;
            if (by_volts) {
                sound(own, stretch.frame(), step_.note, usual_velocity);
            }
        } else if (rescaled || at > step_.up || at < step_.down) {
            const double was = step_.volts;
            take(at);
            if (step_.volts != was) {
                if (by_volts) {
                    sound(own, stretch.frame(), step_.note, usual_velocity);
                }
                pulse_.strike();
            }
        }
        until_it_leaves(stretch);
        stretch.out(Quantizer::pitch, step_.volts);
        stretch.out(Quantizer::gate_out, pulse_.volts(stretch));
        if (!pulse_.on()) {
            stretch.rest();
        }
    }
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        return next_note();
    }
    [[nodiscard]] bool begins_anew() noexcept EVENFLOW_REALTIME override
    {
        known_ = false;
        pulse_.stop();
        return true;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvQuantizer&>(previous);
        take_over_notes(was);
        made().take_over_from(was.made());
        sent_ = was.sent_;
        known_ = was.known_;
        step_ = was.step_;
        by_tuning_ = was.by_tuning_;
        retuned_ = tuned_count_ != was.tuned_count_
                   || !std::equal(tuned_.begin(), tuned_.end(), was.tuned_.begin());
        pulse_.take_over_from(was.pulse_);
    }

private:
    static constexpr std::size_t own = notes; // beside those it takes, the one from the input
    static constexpr auto usual_velocity = static_cast<std::uint8_t>(CvNotes::usual_velocity);

    void starts(std::int64_t frame, std::uint8_t note, std::uint8_t velocity,
                Volts& volts) noexcept EVENFLOW_REALTIME override
    {
        const Step step = nearest(volts.pitch);
        volts.pitch = step.volts;
        sound(note, frame, step.note, velocity);
    }
    void ends(std::int64_t frame, std::uint8_t note) noexcept EVENFLOW_REALTIME override
    {
        quiet(note, frame);
    }

    // The note that is sent for `of` starts, or ends.
    void sound(std::size_t of, std::int64_t frame, double volts, std::uint8_t velocity) noexcept
        EVENFLOW_REALTIME
    {
        sent_.start(made(), of, frame, note_of(volts), velocity, false);
    }
    void quiet(std::size_t of, std::int64_t frame) noexcept EVENFLOW_REALTIME
    {
        sent_.end(made(), of, frame);
    }
    [[nodiscard]] static double note_of(double volts) noexcept EVENFLOW_REALTIME
    {
        return std::clamp(NoteValueSource::middle_pitch + 12.0 * volts, 0.0,
                          static_cast<double>(notes - 1));
    }

    struct Step {
        double volts = 0.0;
        double note = 0.0; // what it is sent as, in volts too
        // Beyond these the input is at another.
        double up = 0.0;
        double down = 0.0;
    };

    // Whether it is another scale than it was.
    bool read_scale(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        const bool other = value(stretch, Quantizer::tuned).first >= 0.5;
        const bool changed = other != by_tuning_ || (other && retuned_);
        by_tuning_ = other;
        retuned_ = false;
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
        return changed || root_ != lay || count_ != had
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
    // The same among the degrees of the tuning, which end.
    [[nodiscard]] Step nearest_tuned(double volts) const noexcept EVENFLOW_REALTIME
    {
        const auto first = tuned_.begin();
        const auto end = first + static_cast<std::ptrdiff_t>(tuned_count_);
        auto at = std::lower_bound(first, end, volts, [](const Degree& each, double than) noexcept {
            return each.volts < than;
        });
        if (at == end || (at != first && volts - (at - 1)->volts <= at->volts - volts)) {
            --at;
        }
        constexpr double far = 1000.0;
        const double above = at + 1 == end ? far : (at + 1)->volts - at->volts;
        const double below = at == first ? far : at->volts - (at - 1)->volts;
        return {.volts = at->volts,
                .note = at->note,
                .up = at->volts + (0.5 + beyond) * above,
                .down = at->volts - (0.5 + beyond) * below};
    }
    [[nodiscard]] Step nearest(double volts) const noexcept EVENFLOW_REALTIME
    {
        if (by_tuning_ && tuned_count_ != 0) {
            return nearest_tuned(volts);
        }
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
                .note = at,
                .up = at + (0.5 + beyond) * above,
                .down = at - (0.5 + beyond) * below};
    }

    // Ends the stretch where the input gets to another step.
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
    }

    std::array<double, Quantizer::max_steps> scale_{}; // from the root up, in volts
    std::size_t count_ = 0;
    double root_ = 0.0; // in volts
    // Of the tuning: what each key sounds at, from the lowest, and what it is without one.
    struct Degree {
        double volts = 0.0;
        double note = 0.0;
        friend bool operator==(const Degree&, const Degree&) = default;
    };
    std::array<Degree, Tuning::keys> tuned_{};
    std::size_t tuned_count_ = 0;
    bool by_tuning_ = false;
    bool retuned_ = false; // since the graph before
    CvSentNotes<notes + 1> sent_;
    bool known_ = false;
    Step step_{};
    CvPulse pulse_; // at a new step, without a gate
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
    constexpr std::array<const char*, outputs> names{"Out", "Gate"};
    return output < names.size() ? names[output] : "";
}

std::unique_ptr<CvModule> Quantizer::module(const ModuleMaking& making) const
{
    return std::make_unique<CvQuantizer>(*this, making.tuning);
}

} // namespace evenflow::engine
