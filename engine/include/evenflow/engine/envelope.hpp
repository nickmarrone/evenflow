// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The envelope (ENV-1 to ENV-7): a kind of Modulator (modulator.hpp), unipolar,
// that something starts (TOOL-47). Its settings, as the document holds them; it
// runs as a CvEnvelope.

#include <evenflow/engine/cv_slopes.hpp>
#include <evenflow/engine/module_kind.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

// Which stages it has (TOOL-67), each by its letter. A stage that is not in the mode takes no time.
enum class EnvelopeMode : std::uint8_t {
    ad,     // up and down to 0, however long it is held
    ar,     // up while it is held, and down from the top even if it still is
    asr,    // up, stays at the top while it is held, and down
    adsr,   // up, down to the sustain level, stays there while it is held, and down
    dahdsr, // the same, with a delay before it and a hold at the top
};
inline constexpr std::array<SettingWord<EnvelopeMode>, 5> envelope_mode_words{
    {{EnvelopeMode::ad, "ad"},
     {EnvelopeMode::ar, "ar"},
     {EnvelopeMode::asr, "asr"},
     {EnvelopeMode::adsr, "adsr"},
     {EnvelopeMode::dahdsr, "dahdsr"}}};

struct EnvelopeSetting {
    static constexpr std::size_t delay = 2;
    static constexpr std::size_t attack = 3;
    static constexpr std::size_t hold = 4;
    static constexpr std::size_t decay = 5;
    static constexpr std::size_t sustain = 6;
    static constexpr std::size_t release = 7;
    static constexpr std::size_t attack_curve = 8;
    static constexpr std::size_t decay_curve = 9;
    static constexpr std::size_t release_curve = 10;
    static constexpr std::size_t mode = 11;
    static constexpr std::size_t loop = 12;
    static constexpr std::size_t from_zero = 13;
    static constexpr std::size_t velocity = 14;
    static constexpr std::size_t legato = 15;
    static constexpr std::size_t gate = 16;
    static constexpr std::size_t gate_velocity = 17;
    static constexpr std::size_t count = 18;
};

struct Envelope {
    static constexpr ModuleWords words{"envelope", "Envelope", "ENV", 'E'};
    static constexpr bool has_level_and_bias = true;
    static constexpr bool runs_per_voice = true;
    static constexpr bool hears_any_per_voice = true;
    // ENV-2, for each of the five times.
    static constexpr double max_seconds = 60.0;
    static constexpr double max_curve = 1.0;

    // ENV-1, ENV-2: how long it waits, rises, stays at its peak, falls to the
    // sustain level, and falls to 0 once let go.
    double delay_s = 0.0;
    double attack_s = 0.005;
    double hold_s = 0.0;
    double decay_s = 0.3;
    double release_s = 0.2;
    // ENV-2: the level it stays at while held, a part of its peak.
    double sustain = 0.7;
    // ENV-3, from -1 to +1, bent as an Amount's curve is (MOD-4): above 0 each goes
    // most of its way early, so that it falls fast and then slowly.
    double attack_curve = 0.0;
    double decay_curve = 0.5;
    double release_curve = 0.5;
    EnvelopeMode mode = EnvelopeMode::adsr;
    // While it is held it starts again as soon as it would stand still or end.
    bool loop = false;
    // ENV-5: started again, it goes from 0 rather than from where it is.
    bool from_zero = false;
    // ENV-6, from 0 to 1: how much a note's velocity scales its peak.
    double velocity = 0.0;
    // ENV-7: shared by several notes, it starts with the first and is let go
    // with the last, rather than starting again with each.
    bool legato = false;

    template <typename Self, typename Settings>
    static void describe(Self& envelope, Settings& settings)
    {
        settings.number("delay_s", envelope.delay_s, 0.0, max_seconds);
        settings.number("attack_s", envelope.attack_s, 0.0, max_seconds);
        settings.number("hold_s", envelope.hold_s, 0.0, max_seconds);
        settings.number("decay_s", envelope.decay_s, 0.0, max_seconds);
        settings.number("sustain", envelope.sustain, 0.0, 1.0);
        settings.number("release_s", envelope.release_s, 0.0, max_seconds);
        settings.number("attack_curve", envelope.attack_curve, -max_curve, max_curve);
        settings.number("decay_curve", envelope.decay_curve, -max_curve, max_curve);
        settings.number("release_curve", envelope.release_curve, -max_curve, max_curve);
        settings.word("mode", envelope.mode, envelope_mode_words);
        settings.flag("loop", envelope.loop, false);
        settings.flag("from_zero", envelope.from_zero, false);
        settings.number("velocity", envelope.velocity, 0.0, 1.0);
        settings.flag("legato", envelope.legato, false);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] static constexpr std::size_t output_count() noexcept
    {
        return SlopeOutput::count;
    }
    [[nodiscard]] std::string output_name(std::size_t output) const
    {
        return SlopeOutput::name(output);
    }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return true; }
    [[nodiscard]] static constexpr bool is_gate(std::size_t output) noexcept
    {
        return output != SlopeOutput::value;
    }
    static constexpr bool notes_start_it = true; // unless something else is patched to it
    [[nodiscard]] static constexpr std::size_t started_by() noexcept
    {
        return EnvelopeSetting::gate;
    }
    // How hard, in volts.
    [[nodiscard]] static constexpr std::size_t struck_by() noexcept
    {
        return EnvelopeSetting::gate_velocity;
    }
    // As it is where each note has a copy of its own (VOX-1), also one that takes over a voice.
    [[nodiscard]] Envelope of_one_note() const
    {
        Envelope own = *this;
        own.from_zero = true;
        own.legato = false;
        return own;
    }
    [[nodiscard]] std::unique_ptr<CvModule> module(const ModuleMaking& making) const;

    friend bool operator==(const Envelope&, const Envelope&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Envelope& envelope);

} // namespace evenflow::engine
