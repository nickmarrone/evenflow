// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the CLAP and VST3 builds of a test plugin share: parameter values, a
// trivial sound engine, and the way the crash plugin crashes. Format glue lives
// in clap/clap_plugin.cpp and vst3/vst3_plugin.cpp.

#include "common/plugin_spec.hpp"
#include "common/recorder_log.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

namespace evenflow::test_plugins {

class PluginCore
{
public:
    explicit PluginCore(Kind kind, std::string_view format)
        : kind_(kind), spec_(spec_for(kind)), log_(spec_.clap_id, format)
    {
        for (const ParamSpec& param : all_params) {
            set_value(param.id, param.default_value);
        }
    }

    Kind kind() const { return kind_; }
    const PluginSpec& spec() const { return spec_; }
    RecorderLog& log() { return log_; }

    // The values are used by two threads at once: a host may save or load the
    // state on the main thread while the audio thread takes parameter changes.
    double value(std::uint32_t id) const { return values_[id].load(std::memory_order_relaxed); }
    void set_value(std::uint32_t id, double plain)
    {
        values_[id].store(plain, std::memory_order_relaxed);
    }
    // What modulation adds to the value until told otherwise (CLAP only); the gain
    // follows it. Audio thread, like the rest of the processing.
    void set_modulation(std::uint32_t id, double amount) { modulation_[id] = amount; }
    std::array<double, param_slots> values() const
    {
        std::array<double, param_slots> copy{};
        for (std::uint32_t id = 0; id < param_slots; ++id) {
            copy[id] = value(id);
        }
        return copy;
    }
    void set_values(const std::array<double, param_slots>& plain)
    {
        for (std::uint32_t id = 0; id < param_slots; ++id) {
            set_value(id, plain[id]);
        }
    }

    void activate(double sample_rate, std::uint32_t max_frames)
    {
        sample_rate_ = sample_rate;
        voices_.fill({});
        modulation_.fill(0.0);
        if (has_latency()) {
            // It takes a new latency only here, as a host expects.
            latency_ = static_cast<std::uint32_t>(
                std::clamp(value(param_latency), 0.0, static_cast<double>(max_test_latency)));
            for (DelayedChannel& channel : delayed_) {
                channel.sound.assign(latency_, 0.0f);
                channel.at = 0;
            }
        }
        mended_ = value(param_break);
        log_.event("activate", {{"sample_rate", sample_rate},
                                {"max_frames", static_cast<std::int64_t>(max_frames)}});
        log_.flush();
    }
    void deactivate()
    {
        log_.event("deactivate", {});
        log_.flush();
    }

    // The host wants it to forget all that it has heard. Audio thread.
    void reset()
    {
        voices_.fill({});
        for (DelayedChannel& channel : delayed_) {
            std::fill(channel.sound.begin(), channel.sound.end(), 0.0f);
        }
        mended_ = value(param_break);
        log_.event("reset", {});
        log_.flush();
    }

    // What the latent effect reports: the latency it has worked with since it
    // was activated. The others have none.
    std::uint32_t latency() const { return latency_; }
    // Whether it must be activated again to take the latency it is set to.
    bool latency_is_stale() const
    {
        return has_latency()
               && static_cast<std::uint32_t>(value(param_latency)) != latency_;
    }

    // Notes that make sound (the instruments); the effect ignores them.
    void note_on(std::int16_t key, double velocity)
    {
        if (key < 0 || key >= 128) {
            return;
        }
        voices_[static_cast<std::size_t>(key)] = {true, 0.0, velocity};
    }
    void note_off(std::int16_t key)
    {
        if (key >= 0 && key < 128) {
            voices_[static_cast<std::size_t>(key)].on = false;
        }
    }

    // Adds `count` frames of sound to out_left/out_right (stereo), at the current gain.
    void render_instrument(float* out_left, float* out_right, std::uint32_t count)
    {
        const double gain = gain_linear();
        for (std::size_t key = 0; key < voices_.size(); ++key) {
            Voice& voice = voices_[key];
            if (!voice.on) {
                continue;
            }
            const double step =
                2.0 * std::numbers::pi * 440.0 *
                std::pow(2.0, (static_cast<double>(key) - 69.0) / 12.0) / sample_rate_;
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto sample =
                    static_cast<float>(std::sin(voice.phase) * voice.velocity * 0.1 * gain);
                out_left[i] += sample;
                out_right[i] += sample;
                voice.phase += step;
            }
            voice.phase = std::fmod(voice.phase, 2.0 * std::numbers::pi);
        }
    }

    // out = in * gain - side, for `count` frames of channel 0 or 1, late by latency();
    // in and out may be the same buffer. `side` is the sidechain, null for none.
    void render_effect(std::size_t channel, const float* in, float* out, std::uint32_t count,
                       const float* side = nullptr)
    {
        const double breaks = value(param_break);
        mended_ = breaks < break_once ? 0.0 : mended_;
        if (breaks >= break_always || (breaks >= break_once && mended_ != breaks)) {
            // On one side, and late in the block, so a host has to look at all of it.
            const float broken = breaks >= break_always ? std::numeric_limits<float>::infinity()
                                                        : std::numeric_limits<float>::quiet_NaN();
            std::copy_n(in, count, out);
            if (channel == 1 && count > 0) {
                out[count - 1] = broken;
            }
            return;
        }
        const auto gain = static_cast<float>(gain_linear());
        DelayedChannel& delayed = delayed_[channel];
        for (std::uint32_t i = 0; i < count; ++i) {
            float sample = in[i] * gain - (side != nullptr ? side[i] : 0.0f);
            if (latency_ > 0) {
                std::swap(sample, delayed.sound[delayed.at]);
                delayed.at = (delayed.at + 1) % latency_;
            }
            out[i] = sample;
        }
    }

    // What further output `number` (from 0) puts out with `left` and `right` on the first,
    // into `out`, one pointer for each of its channels.
    void render_further(std::size_t number, const float* left, const float* right,
                        float* const* out, std::uint32_t start, std::uint32_t count)
    {
        const OutputSpec& output = spec_.further_outputs[number];
        for (std::uint32_t channel = 0; channel < output.channels; ++channel) {
            const float* const in = channel == 0 ? left : right;
            for (std::uint32_t i = start; i < start + count; ++i) {
                out[channel][i] = output.share * in[i];
            }
        }
        const double breaks = value(param_break);
        mended_ = breaks < break_once ? 0.0 : mended_;
        if (number + 1 == spec_.further_outputs.size() && count > 0
            && (breaks >= break_always || (breaks >= break_once && mended_ != breaks))) {
            out[0][start + count - 1] = std::numeric_limits<float>::quiet_NaN();
        }
    }

    // Called for every note-on and parameter change; crashes if it is the command.
    void crash_if_commanded_by_note(std::int16_t key)
    {
        if (kind_ == Kind::crash && key == crash_note_key) {
            crash("note");
        }
    }
    void crash_if_commanded_by_param(std::uint32_t id)
    {
        if (kind_ == Kind::crash && id == param_crash && value(param_crash) >= 0.5) {
            crash("param");
        }
    }

private:
    struct Voice
    {
        bool on = false;
        double phase = 0.0;
        double velocity = 0.0;
    };

    // The last latency() frames of a channel, oldest at `at`.
    struct DelayedChannel
    {
        std::vector<float> sound;
        std::size_t at = 0;
    };

    bool has_latency() const
    {
        return kind_ == Kind::latent_effect || kind_ == Kind::sidechain;
    }

    double gain_linear() const
    {
        return std::pow(10.0, (value(param_gain) + modulation_[param_gain]) / 20.0);
    }

    // Writes the reason to the log first, so a test can tell what killed the process.
    [[noreturn]] void crash(std::string_view trigger)
    {
        const bool abort_mode = value(param_crash_mode) < 0.5;
        log_.event("crash",
                   {{"trigger", trigger}, {"mode", std::string_view{abort_mode ? "abort" : "null_write"}}});
        log_.flush();
        if (!abort_mode) {
            write_nowhere();
        }
        std::abort();
    }

    // UndefinedBehaviorSanitizer would end the program first, in its own way and without the
    // signal: this is to crash as a plugin does.
#ifdef __GNUC__
    __attribute__((no_sanitize("undefined")))
#endif
    static void write_nowhere()
    {
        volatile int* nowhere = nullptr;
        *nowhere = 1;
    }

    Kind kind_;
    PluginSpec spec_;
    RecorderLog log_;
    std::array<std::atomic<double>, param_slots> values_{};
    std::array<double, param_slots> modulation_{};
    std::array<Voice, 128> voices_{};
    std::array<DelayedChannel, 2> delayed_{};
    std::uint32_t latency_ = 0;
    // What Break was at as it was last reset or activated: it does that no more.
    double mended_ = 0.0;
    double sample_rate_ = 44100.0;
};

}  // namespace evenflow::test_plugins
