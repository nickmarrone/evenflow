// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The envelope (ENV-1 to ENV-7): a kind of Modulator (modulator.hpp), unipolar,
// that something starts (TOOL-47). Its settings, as the document holds them; it
// runs as a CvEnvelope.

#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstdint>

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

struct Envelope {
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

    friend bool operator==(const Envelope&, const Envelope&) = default;
};

// Throws std::invalid_argument, saying which, if a setting is outside its limits.
void check_settings(const Envelope& envelope);

} // namespace evenflow::engine
