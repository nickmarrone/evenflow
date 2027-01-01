// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/gate_sequencer.hpp>

#include <evenflow/engine/cv_cycle.hpp>
#include <evenflow/engine/cv_note_events.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <cmath>
#include <optional>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSetting, GateSequencer::count> sequencer_settings{{
    {.key = "length",
     .name = "Length",
     .max = GateSequencer::max_length,
     .initial = 1.0,
     .decimals = 2,
     .share = true},
    {.key = "trigger_s",
     .name = "Trigger",
     .min = GateSequencer::min_trigger,
     .max = GateSequencer::max_trigger,
     .initial = 0.005,
     .unit = "s",
     .decimals = 3},
    detail::gate_input("clock", "Clock", GateSequencer::max_volts),
    detail::gate_input("reset", "Reset", GateSequencer::max_volts),
    {.key = "step",
     .name = "Step",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(gate_step_words.size() - 1),
     .initial = 7.0, // 1/16
     .choices = std::span<const EffectSettingChoice>(detail::cycle_choices)
                    .first(gate_step_words.size())},
    {.key = "direction",
     .name = "Direction",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(detail::direction_choices.size() - 1),
     .choices = detail::direction_choices},
}};

class CvGateSequencer final : public detail::CvKindModule,
                              public CvMakesNotes,
                              public GateSequencerPlaces {
public:
    CvGateSequencer(const GateSequencer& tool, std::uint64_t seed)
        : CvKindModule(tool, detail::GateInputs{.first = GateSequencer::clocks, .count = 2}),
          rows_(tool.rows), seed_(detail::seed_for(seed, tool.sequence))
    {}

    [[nodiscard]] CvLinks links() noexcept override
    {
        return {.sends = &made(), .places = this};
    }
    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        sample_rate_ = sample_rate;
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        direction_ = static_cast<StepDirection>(
            std::lround(value(stretch, GateSequencer::order).first));
        longer_ = value(stretch, GateSequencer::lengths).first;
        trigger_ = value(stretch, GateSequencer::triggers).first;
        const Moved moved = move(stretch);
        for (std::size_t n = 0; n < rows_.size(); ++n) {
            if (moved == Moved::stops || moved == Moved::jumps) {
                sounding_[n].on = false;
                sounding_[n].tied = false;
            }
            if (moved == Moved::steps || moved == Moved::jumps) {
                begin_step(n);
            }
            if (runs_) {
                play(stretch, n);
            }
        }
        until_the_next(stretch);
        put_out(stretch);
        show_places();
    }
    [[nodiscard]] bool begins_anew() noexcept EVENFLOW_REALTIME override
    {
        runs_ = false;
        first_next_ = true;
        since_ = 0;
        period_ = 0.0;
        phase_ = 0.0;
        sounding_ = {};
        return true;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvGateSequencer&>(previous);
        made().take_over_from(was.made());
        sent_ = was.sent_;
        first_next_ = was.first_next_;
        runs_ = was.runs_;
        started_ = was.started_;
        played_ = was.played_;
        song_step_ = was.song_step_;
        first_step_ = was.first_step_;
        since_ = was.since_;
        period_ = was.period_;
        phase_ = was.phase_;
        pace_ = was.pace_;
        sounding_ = was.sounding_;
        show_places();
    }

private:
    void show_places() noexcept EVENFLOW_REALTIME
    {
        for (std::size_t n = 0; n < rows_.size(); ++n) {
            show(n, runs_ ? std::optional(sounding_[n].place) : std::nullopt);
        }
    }

    enum class Moved : std::uint8_t { on, steps, jumps, stops };

    // To where it is on this frame, and by how much of a step it goes on with each.
    Moved move(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        const ModulationTime& time = stretch.time();
        const bool ran = runs_;
        const bool starts = time.starts && started_ != stretch.frame();
        if (starts) {
            started_ = stretch.frame();
            first_step_ = 0;
        }
        first_next_ = first_next_ || stretch.in(GateSequencer::resets).rose;
        const double length = value(stretch, GateSequencer::note).first;
        if (stretch.patched(GateSequencer::clocks)) {
            first_next_ = first_next_ || starts;
            since_ += stretch.elapsed();
            const bool ticks = stretch.in(GateSequencer::clocks).rose;
            if (ticks) {
                // Until there have been two, the step is as long as it is set to.
                period_ = ran && since_ > 0 ? static_cast<double>(since_)
                                            : detail::synced_frames(time, length);
                since_ = 0;
                played_ = std::exchange(first_next_, false) || !ran ? 0 : played_ + 1;
                runs_ = true;
            }
            pace_ = period_ > 0.0 ? 1.0 / period_ : 1.0;
            phase_ = static_cast<double>(since_) * pace_;
            return ticks ? Moved::steps : Moved::on;
        }
        runs_ = time.playing;
        if (!runs_) {
            return ran ? Moved::stops : Moved::on;
        }
        const LfoCycle& step =
            gate_step_words[static_cast<std::size_t>(std::lround(length))].value;
        const CvCycle here = CvCycle::in_song(step, time).after(CvCycle::ahead);
        const bool back = here.phase < std::exchange(phase_, here.phase) - slack;
        pace_ = time.ticks_per_frame / static_cast<double>(step.ticks(time.ticks_per_bar));
        if (ran && !starts && !back && here.cycle == song_step_) {
            return Moved::on;
        }
        const bool follows = ran && !starts && here.cycle == song_step_ + 1;
        song_step_ = here.cycle;
        if (std::exchange(first_next_, false) || song_step_ < first_step_) {
            first_step_ = song_step_;
        }
        played_ = static_cast<std::uint64_t>(song_step_ - first_step_);
        return follows ? Moved::steps : Moved::jumps;
    }

    struct Sounding {
        std::size_t place = 0;           // the step that it is at
        std::optional<std::size_t> step; // that it plays, if it does
        int repeat = 0;                  // the next one
        bool on = false;
        bool tied = false;   // until the next step says how it goes on
        bool falls = false;  // for no time, so that it is struck again
        double ends = 0.0;   // in steps, from where this one began
        double volts = 0.0;  // of the velocity
    };

    void begin_step(std::size_t row) noexcept EVENFLOW_REALTIME
    {
        Sounding& now = sounding_[row];
        const std::vector<GateSequencer::Step>& steps = rows_[row].steps;
        const std::uint64_t seed = seed_ ^ (0x9e3779b97f4a7c15U * (row + 1));
        const std::size_t place = step_played(
            direction_, steps.size(), played_, seed);
        const GateSequencer::Step& step = steps[place];
        const double drawn = 0.5 * (random_value(~seed, played_) + 1.0);
        const bool plays = step.on && (step.chance >= 1.0 || drawn < step.chance);
        now.place = place;
        now.step = plays ? std::optional(place) : std::nullopt;
        now.repeat = 0;
        now.ends -= 1.0;
        if (std::exchange(now.tied, false)) {
            now.ends = 0.0; // here, unless this one goes on with it
            if (plays && now.on) {
                now.repeat = 1;
                hold(now, step, 0);
            }
        }
    }
    // How long the gate is on that begins with a repeat of the step.
    void hold(Sounding& now, const GateSequencer::Step& step, int repeat) noexcept
        EVENFLOW_REALTIME
    {
        const double each = 1.0 / step.repeats;
        const double length = each * step.length * longer_;
        now.tied = step.tied && repeat + 1 == step.repeats;
        now.ends = each * repeat + (length > 0.0 ? length : trigger_ * sample_rate_ * pace_);
    }

    void play(const CvStretch& stretch, std::size_t row) noexcept EVENFLOW_REALTIME
    {
        Sounding& now = sounding_[row];
        const double here = phase_ + slack;
        if (now.on && !now.tied && here >= now.ends) {
            now.on = false;
        }
        if (!now.step) {
            return;
        }
        const GateSequencer::Step& step = rows_[row].steps[*now.step];
        while (now.repeat < step.repeats
               && here >= static_cast<double>(now.repeat) / step.repeats) {
            const int repeat = now.repeat++;
            if (here - static_cast<double>(repeat) / step.repeats >= pace_ + 2.0 * slack) {
                continue; // that was before the song started here
            }
            now.falls = stretch.last(output(row, GateSequencer::gate)) > 0.0;
            now.on = true;
            now.volts = cv_unipolar.high * (step.velocity - 1.0) / 126.0;
            hold(now, step, repeat);
            sent_.start(made(), row, stretch.frame(), rows_[row].pitch,
                        static_cast<std::uint8_t>(step.velocity), true);
        }
    }

    void put_out(CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        for (std::size_t n = 0; n < rows_.size(); ++n) {
            Sounding& now = sounding_[n];
            if (!now.on) {
                sent_.end(made(), n, stretch.frame());
            }
            const bool falls = std::exchange(now.falls, false);
            if (falls) {
                stretch.cut(0);
            }
            stretch.out(output(n, GateSequencer::gate), now.on && !falls ? cv_gate_volts : 0.0);
            stretch.out(output(n, GateSequencer::velocity), now.volts);
        }
    }

    // Ends the stretch where a gate of any row begins or ends.
    void until_the_next(CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        double next = 1.0e9; // in steps
        if (runs_) {
            next = stretch.patched(GateSequencer::clocks) ? next : 1.0;
            for (std::size_t n = 0; n < rows_.size(); ++n) {
                const Sounding& now = sounding_[n];
                if (now.on && !now.tied) {
                    next = std::min(next, now.ends);
                }
                if (now.step) {
                    const int repeats = rows_[n].steps[*now.step].repeats;
                    if (now.repeat < repeats) {
                        next = std::min(next, static_cast<double>(now.repeat) / repeats);
                    }
                }
            }
        }
        const double frames = std::ceil((next - phase_ - slack) / pace_ - 1.0e-6);
        stretch.lengthen();
        if (frames < static_cast<double>(stretch.length())) {
            stretch.cut(std::max<std::int64_t>(1, static_cast<std::int64_t>(frames)));
        }
    }

    [[nodiscard]] static std::size_t output(std::size_t row, GateSequencer::Output which) noexcept
        EVENFLOW_REALTIME
    {
        return row * GateSequencer::of_a_row + which;
    }

    static constexpr double slack = CvCycle::ahead; // rounding, in steps

    std::vector<GateSequencer::Row> rows_;
    std::uint64_t seed_;
    double sample_rate_ = 48000.0;
    // Of the settings, as they are on this frame.
    StepDirection direction_ = StepDirection::forward;
    double longer_ = 1.0;
    double trigger_ = 0.005;

    bool runs_ = false;
    bool first_next_ = false;      // the next step is the first
    std::int64_t started_ = never; // the frame at which the song did
    std::uint64_t played_ = 0;     // steps since the first
    // In time with the song: the step it is at, and the one that was the first.
    std::int64_t song_step_ = 0;
    std::int64_t first_step_ = 0;
    // By a clock: the frames since it ticked, and between the two ticks before.
    std::int64_t since_ = 0;
    double period_ = 0.0;
    double phase_ = 0.0; // how far it is in the step, in steps
    double pace_ = 1.0;  // steps a frame
    std::array<Sounding, GateSequencer::max_rows> sounding_{};
    CvSentNotes<GateSequencer::max_rows> sent_;
};

} // namespace

void check_settings(const GateSequencer& tool)
{
    detail::check_for_project(tool);
}

std::span<const EffectSetting> GateSequencer::settings() const noexcept
{
    return sequencer_settings;
}

std::string GateSequencer::output_name(std::size_t output) const
{
    const char* const name = output % of_a_row == gate ? "Gate" : "Velocity";
    const std::size_t row = output / of_a_row;
    if (row < rows.size() && !rows[row].name.empty()) {
        return rows[row].name + (output % of_a_row == gate ? " gate" : " velocity");
    }
    return rows.size() == 1 ? name : std::string(name) + " " + std::to_string(row + 1);
}

std::unique_ptr<CvModule> GateSequencer::module(const ModuleMaking& making) const
{
    return std::make_unique<CvGateSequencer>(*this, making.seed);
}

} // namespace evenflow::engine
