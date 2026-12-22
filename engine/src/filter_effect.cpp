// SPDX-License-Identifier: AGPL-3.0-or-later

#include "filter_effect.hpp"

#include "dry_wet.hpp"

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

// Two allpass chains of a polyphase IIR halfband, each section a first-order
// allpass (a + z^-1) / (1 + a z^-1) in the square of the sampling rate. The
// chain of six is A0 and the chain of five A1 in H(z) = (A0(z^2) + z^-1
// A1(z^2)) / 2. Their coefficients were designed offline from the elliptic
// halfband phase equations (Valenzuela & Constantinides, "Digital signal
// processing schemes for efficient interpolation and decimation", 1983;
// Regalia, Mitra & Vaidyanathan, "The digital all-pass filter", 1988), by a
// least-squares fit of the phase difference to w/2 on the passband. At
// 44.1 kHz they are flat to 0.1 dB to 20 kHz and attenuate at least 90 dB
// from 24 kHz, with more than 110 dB in the stopband.
constexpr std::array<double, 6> halfband_a0{
    0.019560009542381077, 0.16045359223220648, 0.37709195939321266,
    0.59766378201948211,  0.78842198058005908, 0.95721202562737062};
constexpr std::array<double, 5> halfband_a1{
    0.075508246966811826, 0.264386972903696, 0.49008472468691094,
    0.69711903593268365,  0.87376239989248472};

constexpr double fade_time_seconds = 0.01;
constexpr double resonance_q_max = 45.0;
// A low or high pass has that Q at this resonance, in percent. From there on its
// damping goes on down past nothing, to where it sounds by itself.
constexpr double sounding_from = 90.0;
constexpr double least_damping = -0.03;
// What holds it: damping that grows with what goes round in the section that
// resonates, from this level on.
constexpr double held_from = 0.5;
constexpr double hold_strength = 0.25;
// It sounds by itself only while it hears more than this, and for the time its
// memory of it takes to fade by 60 dB.
constexpr double heard_from = 1.0e-5;
constexpr double heard_seconds = 0.5;
constexpr double butterworth_q = 0.7071067811865476;
constexpr double butterworth_q1_24 = 0.541196100146197;
constexpr double butterworth_q2_24 = 1.3065629648763766;

[[nodiscard]] double q_from_resonance(double base, double resonance) noexcept
    EVENFLOW_REALTIME
{
    const double fraction = std::clamp(resonance, 0.0, 100.0) * 0.01;
    return base * std::exp(fraction * std::log(resonance_q_max / base));
}

// The damping, 1 / Q, of a low or high pass's resonant section.
[[nodiscard]] double damping_from_resonance(double base, double resonance,
                                            double alive) noexcept EVENFLOW_REALTIME
{
    constexpr double at_most_q = 1.0 / resonance_q_max;
    if (!(resonance > sounding_from)) {
        return 1.0 / q_from_resonance(base, resonance * (100.0 / sounding_from));
    }
    const double past =
        (std::min(resonance, 100.0) - sounding_from) / (100.0 - sounding_from);
    return at_most_q + past * alive * (least_damping - at_most_q);
}

[[nodiscard]] double clamp_index(double value, double high) noexcept
    EVENFLOW_REALTIME
{
    const long rounded = std::lround(std::isfinite(value) ? value : 0.0);
    return static_cast<double>(std::clamp<long>(rounded, 0, static_cast<long>(high)));
}

} // namespace

FilterEffect::FilterEffect(double sample_rate, std::uint64_t seed)
    : sample_rate_(sample_rate), seed_(seed),
      fade_frames_(std::max<std::size_t>(
          1, static_cast<std::size_t>(std::lround(sample_rate * fade_time_seconds)))),
      key_(sample_rate, {.mix = FilterSetting::sidechain_mix})
{
    reset();
}

void FilterEffect::reset_cores() noexcept EVENFLOW_REALTIME
{
    for (std::size_t channel = 0; channel < 2; ++channel) {
        for (std::size_t slot = 0; slot < 2; ++slot) {
            path1_[channel][slot] = {};
            path2_[channel][slot] = {};
        }
    }
}

void FilterEffect::reset_halfbands() noexcept EVENFLOW_REALTIME
{
    for (HalfbandState& halfband : halfband_) {
        halfband = {};
    }
}

void FilterEffect::initialize(Settings settings, const ModulationTime& time) noexcept
    EVENFLOW_REALTIME
{
    const SettingsAt at = read_settings(settings, 0);
    core_to_ = 0;
    core_from_ = 0;
    core_config_[0] = {at.type, at.twenty_four};
    core_config_[1] = core_config_[0];
    config_fading_ = false;
    config_ramp_ = {};
    config_ramp_.set_target(0.0, 0);
    reset_cores();
    reset_halfbands();
    envelope_ = 0.0;
    heard_ = 0.0;

    lfo_current_ = {};
    lfo_current_.config = {at.lfo_waveform, at.lfo_synced, at.lfo_cycle};
    lfo_old_ = lfo_current_;
    lfo_fading_ = false;
    lfo_fade_ramp_ = {};
    lfo_fade_ramp_.set_target(0.0, 0);
    forget_lfo_output();
    last_cutoff_[0] = last_cutoff_[1] = at.frequency;

    drive_target_ = at.drive_db > 0.0;
    last_positive_drive_gain_ =
        drive_target_ ? std::pow(10.0, at.drive_db * 0.05) : 1.0;
    drive_ramp_ = {};
    drive_ramp_.set_target(drive_target_ ? 1.0 : 0.0, 0);
    initialized_ = true;
    begin_block_lfo(time);
}

FilterEffect::SettingsAt FilterEffect::read_settings(Settings settings,
                                                      std::size_t frame) const
    noexcept EVENFLOW_REALTIME
{
    const auto value = [settings, frame](std::size_t setting) noexcept EVENFLOW_REALTIME {
        return settings[setting].at(frame);
    };
    SettingsAt at;
    at.type = static_cast<Type>(
        static_cast<int>(clamp_index(value(FilterSetting::type), 3.0)));
    at.twenty_four = clamp_index(value(FilterSetting::slope), 1.0) >= 1.0;
    at.frequency = value(FilterSetting::frequency);
    at.resonance = value(FilterSetting::resonance);
    at.drive_db = value(FilterSetting::drive);
    at.envelope = value(FilterSetting::envelope);
    at.attack_ms = value(FilterSetting::attack);
    at.release_ms = value(FilterSetting::release);
    at.lfo = value(FilterSetting::lfo);
    at.lfo_waveform = static_cast<std::size_t>(
        clamp_index(value(FilterSetting::lfo_waveform),
                    static_cast<double>(lfo_waveform_words.size() - 1)));
    at.lfo_synced = value(FilterSetting::lfo_synced) >= 0.5;
    at.lfo_cycle = static_cast<std::size_t>(
        clamp_index(value(FilterSetting::lfo_cycle),
                    static_cast<double>(lfo_cycle_words.size() - 1)));
    at.lfo_rate = value(FilterSetting::lfo_rate);
    at.lfo_phase = value(FilterSetting::lfo_phase);
    at.mix = value(FilterSetting::mix);
    return at;
}

void FilterEffect::start_config_fade(Config wanted) noexcept EVENFLOW_REALTIME
{
    core_from_ = core_to_;
    core_to_ = 1 - core_to_;
    core_config_[core_to_] = wanted;
    for (std::size_t channel = 0; channel < 2; ++channel) {
        path1_[channel][core_to_] = {};
        path2_[channel][core_to_] = {};
    }
    config_ramp_ = {};
    config_ramp_.set_target(0.0, 0);
    config_ramp_.set_target(1.0, fade_frames_);
    config_fading_ = true;
}

void FilterEffect::finish_config_fade() noexcept EVENFLOW_REALTIME
{
    config_fading_ = false;
    core_from_ = core_to_;
    const std::size_t old = 1 - core_to_;
    for (std::size_t channel = 0; channel < 2; ++channel) {
        path1_[channel][old] = {};
        path2_[channel][old] = {};
    }
    config_ramp_ = {};
    config_ramp_.set_target(0.0, 0);
}

void FilterEffect::follow_voice_time(LfoVoice& voice,
                                     const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    const Tick cycle = cycle_ticks(voice.config, time.ticks_per_bar);
    const Tick tick = time.counted(counts_bars(voice.config));
    const Tick whole = tick / cycle;
    const Tick remainder = tick % cycle;
    voice.cycle = whole;
    voice.phase = (static_cast<double>(remainder) + time.into_tick)
                      / static_cast<double>(cycle)
                  + 1.0e-9;
    if (voice.phase >= 1.0) {
        voice.phase -= 1.0;
        voice.cycle += 1;
    }
}

void FilterEffect::follow_voice_at(LfoVoice& voice, const ModulationTime& time,
                                   std::size_t frame) noexcept EVENFLOW_REALTIME
{
    const double cycle = static_cast<double>(cycle_ticks(voice.config, time.ticks_per_bar));
    const double total = static_cast<double>(time.counted(counts_bars(voice.config)))
                         + time.into_tick
                         + (time.playing ? static_cast<double>(frame) * time.ticks_per_frame
                                         : 0.0);
    const double cycles = std::floor(total / cycle);
    voice.cycle = static_cast<std::int64_t>(cycles);
    voice.phase = total / cycle - cycles + 1.0e-9;
    if (voice.phase >= 1.0) {
        voice.phase -= 1.0;
        voice.cycle += 1;
    }
}

void FilterEffect::begin_block_lfo(const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    const auto begin = [&](LfoVoice& voice) noexcept EVENFLOW_REALTIME {
        if (voice.config.synced) {
            // Much less than a frame, even in the longest cycle, but more than
            // rounding.
            constexpr double same = 1.0e-6;
            const LfoVoice was = voice;
            follow_voice_time(voice, time);
            const double moved =
                static_cast<double>(voice.cycle - was.cycle) + (voice.phase - was.phase);
            // Not where it was going: the transport moved. Where playing starts
            // there is nothing to click, and its first frame counts.
            if (lfo_ran_ && !time.starts && std::abs(moved) > same) {
                leave_lfo();
            }
        } else if (time.starts) {
            voice.phase = 0.0;
            voice.cycle = 0;
        }
    };
    begin(lfo_current_);
    if (lfo_fading_) {
        begin(lfo_old_);
    }
}

void FilterEffect::forget_lfo_output() noexcept EVENFLOW_REALTIME
{
    lfo_ran_ = false;
    lfo_leaving_ = {};
    lfo_leaving_.set_target(0.0, 0);
    last_lfo_[0] = last_lfo_[1] = 0.0;
}

void FilterEffect::leave_lfo() noexcept EVENFLOW_REALTIME
{
    lfo_left_at_[0] = last_lfo_[0];
    lfo_left_at_[1] = last_lfo_[1];
    lfo_leaving_ = {};
    lfo_leaving_.set_target(1.0, 0);
    lfo_leaving_.set_target(0.0, fade_frames_);
}

void FilterEffect::start_lfo_change(const LfoConfig& wanted, const ModulationTime& time,
                                    std::size_t frame) noexcept EVENFLOW_REALTIME
{
    lfo_old_ = lfo_current_;
    lfo_current_.config = wanted;
    if (wanted.synced) {
        follow_voice_at(lfo_current_, time, frame);
    }
    lfo_fading_ = true;
    lfo_fade_ramp_ = {};
    lfo_fade_ramp_.set_target(0.0, 0);
    lfo_fade_ramp_.set_target(1.0, fade_frames_);
}

void FilterEffect::advance_voice(LfoVoice& voice, double rate_hz,
                                 const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    double step = 0.0;
    if (voice.config.synced) {
        const double cycle = static_cast<double>(cycle_ticks(voice.config, time.ticks_per_bar));
        step = time.playing ? time.ticks_per_frame / cycle : 0.0;
    } else {
        step = rate_hz * time.seconds_per_frame;
    }
    voice.phase += step;
    const double ended = std::floor(voice.phase);
    voice.phase -= ended;
    voice.cycle += static_cast<std::int64_t>(ended);
}

double FilterEffect::voice_value(const LfoVoice& voice, double phase_offset) const noexcept
    EVENFLOW_REALTIME
{
    const double place = voice.phase + phase_offset;
    const double ended = std::floor(place);
    const double wrapped = place - ended;
    const std::uint64_t cycle =
        static_cast<std::uint64_t>(voice.cycle + (ended > 0.0 ? 1 : 0));
    Lfo lfo = lfo_template_;
    lfo.waveform =
        lfo_waveform_words[voice.config.waveform < lfo_waveform_words.size()
                               ? voice.config.waveform
                               : 0]
            .value;
    return lfo_output(lfo, wrapped, cycle, seed_);
}

void FilterEffect::step_lfo(const SettingsAt& at, const ModulationTime& time, double& left_out,
                            double& right_out, bool compute_output,
                            std::size_t frame) noexcept EVENFLOW_REALTIME
{
    const LfoConfig wanted{at.lfo_waveform, at.lfo_synced, at.lfo_cycle};
    if (!lfo_fading_ && wanted != lfo_current_.config) {
        start_lfo_change(wanted, time, frame);
    }
    double weight = 1.0;
    if (lfo_fading_) {
        weight = lfo_fade_ramp_.next();
    }
    const double leaving = lfo_leaving_.next();
    if (compute_output) {
        double offset = std::fmod(at.lfo_phase / 360.0, 1.0);
        if (offset < 0.0) {
            offset += 1.0;
        }
        const double current_left = voice_value(lfo_current_, 0.0);
        const double current_right = voice_value(lfo_current_, offset);
        if (lfo_fading_) {
            const double old_left = voice_value(lfo_old_, 0.0);
            const double old_right = voice_value(lfo_old_, offset);
            left_out = old_left + weight * (current_left - old_left);
            right_out = old_right + weight * (current_right - old_right);
        } else {
            left_out = current_left;
            right_out = current_right;
        }
        if (leaving != 0.0) {
            left_out += leaving * (lfo_left_at_[0] - left_out);
            right_out += leaving * (lfo_left_at_[1] - right_out);
        }
    } else {
        left_out = 0.0;
        right_out = 0.0;
    }
    lfo_ran_ = true;
    advance_voice(lfo_current_, at.lfo_rate, time);
    if (lfo_fading_) {
        advance_voice(lfo_old_, at.lfo_rate, time);
        if (lfo_fade_ramp_.settled() && lfo_fade_ramp_.value() >= 1.0) {
            lfo_fading_ = false;
            lfo_fade_ramp_ = {};
            lfo_fade_ramp_.set_target(0.0, 0);
        }
    }
}

FilterEffect::CoreCoeffs FilterEffect::coefficients(const Config& config, double resonance,
                                                    double alive) noexcept EVENFLOW_REALTIME
{
    CoreCoeffs coeffs;
    coeffs.type = config.type;
    coeffs.twenty_four = config.twenty_four;
    if (config.type == Type::low_pass || config.type == Type::high_pass) {
        coeffs.hold = hold_strength * std::clamp(resonance * 0.01, 0.0, 1.0);
        if (config.twenty_four) {
            coeffs.k1 = 1.0 / butterworth_q1_24;
            coeffs.k2 = damping_from_resonance(butterworth_q2_24, resonance, alive);
        } else {
            coeffs.k1 = damping_from_resonance(butterworth_q, resonance, alive);
        }
        return coeffs;
    }
    // At their frequency these are as loud whatever the resonance, so they have
    // nothing to hold, and nothing to sound with.
    const double k = 1.0 / q_from_resonance(butterworth_q, resonance);
    coeffs.k1 = k;
    coeffs.k2 = k;
    return coeffs;
}

double FilterEffect::process_core(double x, const CoreCoeffs& coeffs,
                                  CoreState& state) noexcept EVENFLOW_REALTIME
{
    const auto svf = [&coeffs](double in, double k, SvfState& s) noexcept EVENFLOW_REALTIME {
        const double a1 = 1.0 / (1.0 + coeffs.g * (coeffs.g + k));
        const double a2 = coeffs.g * a1;
        const double a3 = coeffs.g * a2;
        const double v3 = in - s.ic2;
        const double v1 = a1 * s.ic1 + a2 * v3;
        const double v2 = s.ic2 + a2 * s.ic1 + a3 * v3;
        s.ic1 = 2.0 * v1 - s.ic1;
        s.ic2 = 2.0 * v2 - s.ic2;
        return SvfOut{.low = v2, .band = v1, .high = in - k * v1 - v2};
    };
    const auto select = [&coeffs](const SvfOut& out, double k) noexcept EVENFLOW_REALTIME {
        switch (coeffs.type) {
        case Type::low_pass: return out.low;
        case Type::high_pass: return out.high;
        case Type::band_pass: return k * out.band;
        case Type::notch: break;
        }
        return out.low + out.high;
    };
    const auto held = [&coeffs](double k, const SvfState& s) noexcept EVENFLOW_REALTIME {
        return k + coeffs.hold * std::max(0.0, std::abs(s.ic1) - held_from);
    };
    if (!coeffs.twenty_four) {
        const double k = held(coeffs.k1, state.section[0]);
        return select(svf(x, k, state.section[0]), k);
    }
    const SvfOut first = svf(x, coeffs.k1, state.section[0]);
    const double middle = select(first, coeffs.k1);
    const double k = held(coeffs.k2, state.section[1]);
    return select(svf(middle, k, state.section[1]), k);
}

double FilterEffect::allpass_chain(double x, double* states, std::size_t count,
                                   const double* coefficients) noexcept EVENFLOW_REALTIME
{
    double y = x;
    for (std::size_t n = 0; n < count; ++n) {
        const double a = coefficients[n];
        const double input = y;
        const double output = a * input + states[n];
        states[n] = input - a * output;
        y = output;
    }
    return y;
}

void FilterEffect::process(Settings settings, const ModulationTime& time, double* left,
                           double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    if (!initialized_) {
        initialize(settings, time);
    }
    begin_block_lfo(time);
    const auto smoothing_value = [this](double milliseconds) noexcept EVENFLOW_REALTIME {
        if (!(milliseconds > 0.0)) {
            return 1.0;
        }
        return 1.0 - std::exp(-std::log(10.0) / (milliseconds * 1.0e-3 * sample_rate_));
    };
    const bool attack_steady = settings[FilterSetting::attack].steady;
    const bool release_steady = settings[FilterSetting::release].steady;
    const double steady_attack =
        attack_steady ? smoothing_value(settings[FilterSetting::attack].value) : 0.0;
    const double steady_release =
        release_steady ? smoothing_value(settings[FilterSetting::release].value) : 0.0;

    const double forget = std::pow(10.0, -3.0 / (heard_seconds * sample_rate_));

    for (std::size_t n = 0; n < frames; ++n) {
        const SettingsAt at = read_settings(settings, n);
        const double dry_left = left[n];
        const double dry_right = right[n];
        heard_ = std::max({std::abs(dry_left), std::abs(dry_right), heard_ * forget});
        const double alive = std::min(1.0, heard_ / heard_from);

        const Config wanted{at.type, at.twenty_four};
        if (!config_fading_ && !(wanted == core_config_[core_to_])) {
            start_config_fade(wanted);
        }
        double config_weight = 1.0;
        if (config_fading_) {
            config_weight = config_ramp_.next();
        }

        // Envelope: stereo peak of what it listens to, one-pole attack/release to 90 %
        // in its time.
        const auto [key_left, key_right] = key_.at(settings, n, dry_left, dry_right);
        const double peak = std::max(std::abs(key_left), std::abs(key_right));
        const double attack = attack_steady ? steady_attack : smoothing_value(at.attack_ms);
        const double release = release_steady ? steady_release : smoothing_value(at.release_ms);
        if (peak > envelope_) {
            envelope_ += attack * (peak - envelope_);
        } else {
            envelope_ += release * (peak - envelope_);
        }
        const double env_octaves = at.envelope * envelope_;

        double lfo_left = 0.0;
        double lfo_right = 0.0;
        step_lfo(at, time, lfo_left, lfo_right, at.lfo != 0.0, n);
        last_lfo_[0] = lfo_left;
        last_lfo_[1] = lfo_right;
        const double lfo_octaves_left = at.lfo * lfo_left;
        const double lfo_octaves_right = at.lfo * lfo_right;

        const bool same_octaves = lfo_octaves_left == lfo_octaves_right;
        const auto cutoff_for = [&](double octaves, double fs_run) noexcept EVENFLOW_REALTIME {
            const double shift = env_octaves + octaves;
            const double f = shift == 0.0 ? at.frequency
                                          : at.frequency * std::exp2(shift);
            return std::clamp(f, 20.0, std::min(20000.0, 0.45 * fs_run));
        };
        const double cutoff1_left = cutoff_for(lfo_octaves_left, sample_rate_);
        const double cutoff1_right =
            same_octaves ? cutoff1_left : cutoff_for(lfo_octaves_right, sample_rate_);
        last_cutoff_[0] = cutoff1_left;
        last_cutoff_[1] = cutoff1_right;

        // Drive: 1x at 0 dB, 2x with saturation above it, crossfaded.
        const bool want_drive = at.drive_db > 0.0;
        if (want_drive != drive_target_) {
            if (drive_ramp_.settled()) {
                if (want_drive && drive_ramp_.value() <= 0.0) {
                    for (std::size_t channel = 0; channel < 2; ++channel) {
                        for (std::size_t slot = 0; slot < 2; ++slot) {
                            path2_[channel][slot] = {};
                        }
                    }
                    reset_halfbands();
                } else if (!want_drive && drive_ramp_.value() >= 1.0) {
                    for (std::size_t channel = 0; channel < 2; ++channel) {
                        for (std::size_t slot = 0; slot < 2; ++slot) {
                            path1_[channel][slot] = {};
                        }
                    }
                }
            }
            drive_target_ = want_drive;
            drive_ramp_.set_target(want_drive ? 1.0 : 0.0, fade_frames_);
        }
        const double drive_gain =
            want_drive ? std::pow(10.0, at.drive_db * 0.05) : last_positive_drive_gain_;
        if (want_drive) {
            last_positive_drive_gain_ = drive_gain;
        }
        const bool ramp_was_settled = drive_ramp_.settled();
        const double drive_weight = drive_ramp_.next();
        const bool run_1x = drive_weight < 1.0;
        const bool run_2x = drive_weight > 0.0;
        const double inverse_drive_gain = 1.0 / drive_gain;

        const CoreCoeffs to_base =
            coefficients(core_config_[core_to_], at.resonance, alive);
        const CoreCoeffs from_base =
            config_fading_ ? coefficients(core_config_[core_from_], at.resonance, alive)
                           : to_base;
        const auto run_core = [&](CoreState* slots, double input,
                                  const CoreCoeffs& to) noexcept EVENFLOW_REALTIME {
            const double to_out = process_core(input, to, slots[core_to_]);
            if (!config_fading_) {
                return to_out;
            }
            CoreCoeffs from = from_base;
            from.g = to.g;
            const double from_out = process_core(input, from, slots[core_from_]);
            return from_out + config_weight * (to_out - from_out);
        };

        double path1_left = 0.0;
        double path1_right = 0.0;
        double path2_left = 0.0;
        double path2_right = 0.0;

        if (run_1x) {
            const double g1_left =
                std::tan(std::numbers::pi * cutoff1_left / sample_rate_);
            const double g1_right =
                same_octaves ? g1_left
                             : std::tan(std::numbers::pi * cutoff1_right / sample_rate_);
            CoreCoeffs coeffs = to_base;
            coeffs.g = g1_left;
            path1_left = run_core(path1_[0], dry_left, coeffs);
            coeffs.g = g1_right;
            path1_right = run_core(path1_[1], dry_right, coeffs);
        }
        if (run_2x) {
            const double cutoff2_left = cutoff_for(lfo_octaves_left, 2.0 * sample_rate_);
            const double cutoff2_right =
                same_octaves ? cutoff2_left
                             : cutoff_for(lfo_octaves_right, 2.0 * sample_rate_);
            const double g2_left =
                std::tan(std::numbers::pi * cutoff2_left / (2.0 * sample_rate_));
            const double g2_right =
                same_octaves ? g2_left
                             : std::tan(std::numbers::pi * cutoff2_right / (2.0 * sample_rate_));
            const auto process_2x = [&](std::size_t channel, double dry, double g,
                                        HalfbandState& halfband) noexcept EVENFLOW_REALTIME {
                const double even = allpass_chain(dry, halfband.up_a0.data(), halfband_a0.size(),
                                                  halfband_a0.data());
                const double odd = allpass_chain(dry, halfband.up_a1.data(), halfband_a1.size(),
                                                 halfband_a1.data());
                // The gain comes off ahead of the filter, whose resonance is held at a
                // level of its own.
                const double saturated_even = inverse_drive_gain * std::tanh(drive_gain * even);
                const double saturated_odd = inverse_drive_gain * std::tanh(drive_gain * odd);
                CoreCoeffs coeffs = to_base;
                coeffs.g = g;
                const double filtered_even =
                    run_core(path2_[channel], saturated_even, coeffs);
                const double filtered_odd =
                    run_core(path2_[channel], saturated_odd, coeffs);
                const double down_even =
                    allpass_chain(filtered_even, halfband.down_a0.data(),
                                  halfband_a0.size(), halfband_a0.data());
                const double down_odd =
                    allpass_chain(filtered_odd, halfband.down_a1.data(),
                                  halfband_a1.size(), halfband_a1.data());
                const double out = 0.5 * (down_even + halfband.down_a1_previous);
                halfband.down_a1_previous = down_odd;
                return out;
            };
            path2_left = process_2x(0, dry_left, g2_left, halfband_[0]);
            path2_right = process_2x(1, dry_right, g2_right, halfband_[1]);
        }

        double wet_left = 0.0;
        double wet_right = 0.0;
        if (run_1x && run_2x) {
            wet_left = path1_left + drive_weight * (path2_left - path1_left);
            wet_right = path1_right + drive_weight * (path2_right - path1_right);
        } else if (run_2x) {
            wet_left = path2_left;
            wet_right = path2_right;
        } else {
            wet_left = path1_left;
            wet_right = path1_right;
        }

        const double mix = std::clamp(at.mix * 0.01, 0.0, 1.0);
        left[n] = dry_wet_blend(dry_left, wet_left, mix);
        right[n] = dry_wet_blend(dry_right, wet_right, mix);

        if (!ramp_was_settled && drive_ramp_.settled()) {
            if (drive_weight >= 1.0) {
                for (std::size_t channel = 0; channel < 2; ++channel) {
                    for (std::size_t slot = 0; slot < 2; ++slot) {
                        path1_[channel][slot] = {};
                    }
                }
            } else if (drive_weight <= 0.0) {
                for (std::size_t channel = 0; channel < 2; ++channel) {
                    for (std::size_t slot = 0; slot < 2; ++slot) {
                        path2_[channel][slot] = {};
                    }
                }
                reset_halfbands();
            }
        }
        if (config_fading_ && config_ramp_.settled() && config_ramp_.value() >= 1.0) {
            finish_config_fade();
        }
    }
}

void FilterEffect::skip(Settings settings, const ModulationTime& time,
                        std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    key_.skip(frames);
    if (!initialized_) {
        initialize(settings, time);
    }
    begin_block_lfo(time);
    // A synced LFO finds its place again from the transport, so only one that runs
    // freely has to be carried on.
    const SettingsAt last = read_settings(settings, frames - 1);
    if (!lfo_current_.config.synced) {
        const DestinationBlock& rate = settings[FilterSetting::lfo_rate];
        double cycles = 0.0;
        if (rate.steady) {
            cycles = rate.value * static_cast<double>(frames);
        } else {
            for (std::size_t n = 0; n < frames; ++n) {
                cycles += rate.at(n);
            }
        }
        advance_voice(lfo_current_, cycles, time);
    }
    core_to_ = 0;
    core_from_ = 0;
    core_config_[0] = {last.type, last.twenty_four};
    core_config_[1] = core_config_[0];
    config_fading_ = false;
    config_ramp_ = {};
    config_ramp_.set_target(0.0, 0);
    lfo_current_.config = {last.lfo_waveform, last.lfo_synced, last.lfo_cycle};
    lfo_fading_ = false;
    lfo_fade_ramp_ = {};
    lfo_fade_ramp_.set_target(0.0, 0);
    forget_lfo_output();
    drive_target_ = last.drive_db > 0.0;
    last_positive_drive_gain_ =
        drive_target_ ? std::pow(10.0, last.drive_db * 0.05) : 1.0;
    drive_ramp_ = {};
    drive_ramp_.set_target(drive_target_ ? 1.0 : 0.0, 0);
    envelope_ = 0.0;
    heard_ = 0.0;
    reset_cores();
    reset_halfbands();
}

bool FilterEffect::rings() const noexcept EVENFLOW_REALTIME
{
    if (!initialized_) {
        return false;
    }
    constexpr double threshold = 1.0e-6;
    if (std::abs(envelope_) > threshold) {
        return true;
    }
    const auto core_rings = [](const CoreState& state) noexcept EVENFLOW_REALTIME {
        return std::abs(state.section[0].ic1) > threshold
               || std::abs(state.section[0].ic2) > threshold
               || std::abs(state.section[1].ic1) > threshold
               || std::abs(state.section[1].ic2) > threshold;
    };
    for (std::size_t channel = 0; channel < 2; ++channel) {
        for (std::size_t slot = 0; slot < 2; ++slot) {
            if (core_rings(path1_[channel][slot]) || core_rings(path2_[channel][slot])) {
                return true;
            }
        }
        const HalfbandState& halfband = halfband_[channel];
        for (double value : halfband.up_a0) {
            if (std::abs(value) > threshold) {
                return true;
            }
        }
        for (double value : halfband.up_a1) {
            if (std::abs(value) > threshold) {
                return true;
            }
        }
        for (double value : halfband.down_a0) {
            if (std::abs(value) > threshold) {
                return true;
            }
        }
        for (double value : halfband.down_a1) {
            if (std::abs(value) > threshold) {
                return true;
            }
        }
        if (std::abs(halfband.down_a1_previous) > threshold) {
            return true;
        }
    }
    return false;
}

void FilterEffect::reset() noexcept EVENFLOW_REALTIME
{
    initialized_ = false;
    core_config_[0] = {};
    core_config_[1] = {};
    core_from_ = 0;
    core_to_ = 0;
    config_fading_ = false;
    config_ramp_ = {};
    drive_target_ = false;
    drive_ramp_ = {};
    last_positive_drive_gain_ = 1.0;
    envelope_ = 0.0;
    heard_ = 0.0;
    key_.reset();
    lfo_template_ = {};
    lfo_current_ = {};
    lfo_old_ = {};
    lfo_fading_ = false;
    lfo_fade_ramp_ = {};
    forget_lfo_output();
    last_cutoff_[0] = last_cutoff_[1] = 0.0;
    reset_cores();
    reset_halfbands();
}

} // namespace evenflow::engine
