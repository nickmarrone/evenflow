// SPDX-License-Identifier: AGPL-3.0-or-later

#include "effect_lfo.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

namespace {

// std::floor() of what is not below 0, which not every processor has an instruction for.
double whole(double of) noexcept EVENFLOW_REALTIME
{
    return static_cast<double>(static_cast<std::int64_t>(of));
}

} // namespace

// What one that is synced goes on by in a frame.
void EffectLfo::pace(Voice& voice, const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    const double cycle = static_cast<double>(cycle_ticks(voice.config, time.ticks_per_bar));
    voice.step = time.playing ? time.ticks_per_frame / cycle : 0.0;
}

void EffectLfo::start(const Config& config, const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    current_ = {};
    stay(config);
    old_ = current_;
    begin_block(time);
}

void EffectLfo::stay(const Config& config) noexcept EVENFLOW_REALTIME
{
    current_.config = config;
    fading_ = false;
    fade_ = {};
    fade_.set_target(0.0, 0);
    forget_output();
}

void EffectLfo::skip(const Config& config, const DestinationBlock& rate,
                     const ModulationTime& time, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    begin_block(time);
    // A synced one finds its place again from the transport, so only one that runs freely
    // has to be carried on.
    if (!current_.config.synced) {
        double cycles = 0.0;
        if (rate.steady) {
            cycles = rate.value * static_cast<double>(frames);
        } else {
            for (std::size_t n = 0; n < frames; ++n) {
                cycles += rate.at(n);
            }
        }
        advance(current_, cycles, time);
    }
    stay(config);
}

void EffectLfo::reset() noexcept EVENFLOW_REALTIME
{
    current_ = {};
    old_ = {};
    stay({});
}

Tick EffectLfo::cycle_ticks(const Config& config, Tick ticks_per_bar) noexcept EVENFLOW_REALTIME
{
    const auto index = config.cycle < lfo_cycle_words.size() ? config.cycle : 0;
    return lfo_cycle_words[index].value.ticks(ticks_per_bar);
}

bool EffectLfo::counts_bars(const Config& config) noexcept EVENFLOW_REALTIME
{
    const auto index = config.cycle < lfo_cycle_words.size() ? config.cycle : 0;
    return lfo_cycle_words[index].value.bars > 0;
}

void EffectLfo::follow(Voice& voice,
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

void EffectLfo::follow_at(Voice& voice, const ModulationTime& time,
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

void EffectLfo::begin_block(const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    const auto begin = [&](Voice& voice) noexcept EVENFLOW_REALTIME {
        pace(voice, time);
        if (voice.config.synced) {
            // Much less than a frame, even in the longest cycle, but more than
            // rounding.
            constexpr double same = 1.0e-6;
            const Voice was = voice;
            follow(voice, time);
            const double moved =
                static_cast<double>(voice.cycle - was.cycle) + (voice.phase - was.phase);
            // Not where it was going: the transport moved. Where playing starts
            // there is nothing to click, and its first frame counts.
            if (ran_ && !time.starts && std::abs(moved) > same) {
                leave();
            }
        } else if (time.starts) {
            voice.phase = 0.0;
            voice.cycle = 0;
        }
    };
    begin(current_);
    if (fading_) {
        begin(old_);
    }
}

void EffectLfo::forget_output() noexcept EVENFLOW_REALTIME
{
    ran_ = false;
    leaving_ = {};
    leaving_.set_target(0.0, 0);
    last_ = {};
}

void EffectLfo::leave() noexcept EVENFLOW_REALTIME
{
    left_at_ = last_;
    leaving_ = {};
    leaving_.set_target(1.0, 0);
    leaving_.set_target(0.0, fade_frames_);
}

void EffectLfo::change(const Config& wanted, const ModulationTime& time,
                                    std::size_t frame) noexcept EVENFLOW_REALTIME
{
    old_ = current_;
    current_.config = wanted;
    pace(current_, time);
    if (wanted.synced) {
        follow_at(current_, time, frame);
    }
    fading_ = true;
    fade_ = {};
    fade_.set_target(0.0, 0);
    fade_.set_target(1.0, fade_frames_);
}

void EffectLfo::advance(Voice& voice, double rate_hz,
                                 const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    voice.phase += voice.config.synced ? voice.step : rate_hz * time.seconds_per_frame;
    const double ended = whole(voice.phase);
    voice.phase -= ended;
    voice.cycle += static_cast<std::int64_t>(ended);
}

void EffectLfo::values(const Voice& voice, std::span<const double> offsets,
                       std::span<double> out) const noexcept EVENFLOW_REALTIME
{
    Lfo lfo;
    lfo.waveform =
        lfo_waveform_words[voice.config.waveform < lfo_waveform_words.size()
                               ? voice.config.waveform
                               : 0]
            .value;
    if (lfo.waveform != LfoWaveform::random) { // the same in every cycle
        for (std::size_t n = 0; n < out.size(); ++n) {
            const double place = voice.phase + offsets[n];
            out[n] = place - whole(place);
        }
        lfo_outputs(lfo, out);
        return;
    }
    for (std::size_t n = 0; n < out.size(); ++n) {
        const double place = voice.phase + offsets[n];
        const double ended = whole(place);
        out[n] = lfo_output(
            lfo, place - ended,
            static_cast<std::uint64_t>(voice.cycle + static_cast<std::int64_t>(ended)), seed_);
    }
}

bool EffectLfo::steady(std::span<const DestinationBlock> settings,
                       std::size_t first) noexcept EVENFLOW_REALTIME
{
    return std::ranges::all_of(settings.subspan(first, 5),
                               [](const DestinationBlock& each) noexcept EVENFLOW_REALTIME {
                                   return each.steady;
                               });
}

EffectLfo::At EffectLfo::read(std::span<const DestinationBlock> settings, std::size_t first,
                              std::size_t n) noexcept EVENFLOW_REALTIME
{
    const auto place = [&](std::size_t setting, std::size_t count) noexcept EVENFLOW_REALTIME {
        const double value = settings[first + setting].at(n);
        return static_cast<std::size_t>(std::clamp(
            std::round(std::isfinite(value) ? value : 0.0), 0.0, static_cast<double>(count - 1)));
    };
    return {.config = {.waveform = place(0, lfo_waveform_words.size()),
                       .synced = settings[first + 1].at(n) >= 0.5,
                       .cycle = place(2, lfo_cycle_words.size())},
            .rate = settings[first + 3].at(n),
            .phase = settings[first + 4].at(n)};
}

std::array<double, 2> EffectLfo::next(const At& at, const ModulationTime& time, std::size_t n,
                                      bool heard) noexcept EVENFLOW_REALTIME
{
    double offset = std::fmod(at.phase / 360.0, 1.0);
    if (offset < 0.0) {
        offset += 1.0;
    }
    const std::array<double, 2> offsets{0.0, offset};
    std::array<double, 2> out{};
    next(at, time, n, heard, offsets, out);
    return out;
}

void EffectLfo::next(const At& at, const ModulationTime& time, std::size_t n, bool heard,
                     std::span<const double> offsets,
                     std::span<double> out) noexcept EVENFLOW_REALTIME
{
    if (!fading_ && at.config != current_.config) {
        change(at.config, time, n);
    }
    double weight = 1.0;
    if (fading_) {
        weight = fade_.next();
    }
    const double leaving = leaving_.next();
    std::array<double, most_places> now{};
    std::array<double, most_places> old{};
    if (heard) {
        values(current_, offsets, std::span{now}.first(out.size()));
        if (fading_) {
            values(old_, offsets, std::span{old}.first(out.size()));
        }
    }
    for (std::size_t place = 0; place < out.size(); ++place) {
        double value_out = 0.0;
        if (heard) {
            value_out = now[place];
            if (fading_) {
                value_out = old[place] + weight * (value_out - old[place]);
            }
            if (leaving != 0.0) {
                value_out += leaving * (left_at_[place] - value_out);
            }
        }
        out[place] = value_out;
        last_[place] = value_out;
    }
    ran_ = true;
    advance(current_, at.rate, time);
    if (fading_) {
        advance(old_, at.rate, time);
        if (fade_.settled() && fade_.value() >= 1.0) {
            fading_ = false;
            fade_ = {};
            fade_.set_target(0.0, 0);
        }
    }
}

} // namespace evenflow::engine
