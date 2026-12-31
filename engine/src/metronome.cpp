// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/metronome.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {
namespace {

// The envelope falls to this fraction of its start over the click: -60 dB.
constexpr double final_envelope = 1e-3;

} // namespace

void Metronome::set_volume(double volume) noexcept
{
    if (std::isnan(volume)) {
        return;
    }
    volume_.store(std::clamp(volume, 0.0, 1.0), std::memory_order_relaxed);
}

void Metronome::set_output(std::int32_t channel) noexcept
{
    output_.store(channel < cue_output ? main_output : channel, std::memory_order_relaxed);
}

void Metronome::prepare(std::uint32_t sample_rate) noexcept
{
    sample_rate_ = std::max<std::uint32_t>(sample_rate, 1);
    click_frames_ = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::lround(sample_rate_ * click_seconds)));
    decay_ = std::pow(final_envelope, 1.0 / static_cast<double>(click_frames_));
    voice_ = Voice{};
}

void Metronome::start(bool accent) noexcept EVENFLOW_REALTIME
{
    // A click still sounding is cut off by the next one (beats closer than a
    // click are possible at the fastest tempos).
    voice_ = Voice{
        .left = click_frames_,
        .level = accent ? accent_level : beat_level,
        .phase = 0.0,
        .phase_step = 2.0 * std::numbers::pi * (accent ? accent_hz : beat_hz)
                      / static_cast<double>(sample_rate_),
        .envelope = 1.0,
    };
}

void Metronome::play(Voice& voice, double* out, std::size_t count, double volume) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t n = std::min(count, voice.left);
    const double gain = voice.level * volume;
    for (std::size_t i = 0; i < n; ++i) {
        out[i] = gain * voice.envelope * std::cos(voice.phase);
        voice.phase += voice.phase_step;
        voice.envelope *= decay_;
    }
    voice.left -= n;
}

void Metronome::render(const TransportBlock& block, std::size_t begin, std::size_t count,
                       double* out) noexcept EVENFLOW_REALTIME
{
    std::fill_n(out, count, 0.0);
    const double volume = volume_.load(std::memory_order_relaxed);
    std::size_t done = 0; // frames of out written

    const Meter& meter = block.meter();
    const Tick per_beat = meter.signature.ticks_per_beat();
    // The first beat from `first` on, and every one after up to `end`, counted from the first
    // of the bars.
    const auto click = [&](Tick origin, Tick first, Tick end,
                           const auto& sample_of) noexcept EVENFLOW_REALTIME {
        for (Tick beat = (first - origin + per_beat - 1) / per_beat;
             origin + beat * per_beat < end; ++beat) {
            const std::size_t at = sample_of(origin + beat * per_beat);
            if (at < begin) {
                continue; // in an earlier chunk of this block
            }
            if (at >= begin + count) {
                break;
            }
            const std::size_t position = at - begin;
            play(voice_, out + done, position - done, volume);
            done = position;
            start(beat % meter.signature.numerator == 0);
        }
    };
    if (const auto& counted = block.count_in()) {
        click(0, counted->first_tick, counted->end_tick,
              [&](Tick tick) noexcept EVENFLOW_REALTIME {
                  return static_cast<std::size_t>(
                      block.rate().samples_until(counted->start, tick));
              });
    } else if (block.playing() && enabled_.load(std::memory_order_relaxed)) {
        click(meter.origin, block.first_tick(), block.end_tick(),
              [&](Tick tick) noexcept EVENFLOW_REALTIME {
                  return std::size_t{block.sample_offset(tick)};
              });
    }
    play(voice_, out + done, count - done, volume);
}

} // namespace evenflow::engine
