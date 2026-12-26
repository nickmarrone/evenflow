// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The patch of acceptance scenario 61 (docs/spec/m4/10-acceptance.md), which is played through the
// loopback and into VCV Rack.

#include <evenflow/engine/attenuverter.hpp>
#include <evenflow/engine/bernoulli_gate.hpp>
#include <evenflow/engine/hold.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/quantizer.hpp>
#include <evenflow/engine/rectifier.hpp>
#include <evenflow/engine/segments.hpp>

#include <cstddef>
#include <cstdint>

namespace evenflow::test {

inline constexpr std::size_t patch_notes = 8; // one on each beat

// An LFO at 0.7 Hz goes through an Attenuverter that turns it over, a Rectifier and a Quantizer to
// the Hardware CV out "Pitch". Hold takes its value at each note, for "Held", and a Bernoulli Gate
// sends the gates to one of two envelopes, for "A" and "B".
inline void patch_of_modules(engine::Project& project)
{
    using namespace engine;
    constexpr double volt_for_volt = 5.0 / 20.0; // of an output of a module to a CV level
    constexpr Tick beat = ticks_per_quarter_note;
    const TrackId keys = project.add_midi_track("Keys");
    const ClipId clip = project.create_midi_clip_at(keys, 0, static_cast<Tick>(patch_notes) * beat);
    for (std::size_t n = 0; n < patch_notes; ++n) {
        project.add_midi_note(clip, {.pitch = static_cast<std::uint8_t>(60 + n),
                                     .start = static_cast<Tick>(n) * beat,
                                     .length = beat / 2});
    }
    const auto output = [&](const char* name) {
        return project.add_device(keys, CvLevelDevice{.output = name});
    };
    const auto patch = [&](const ModulationSource& from, ModulatorId to, std::size_t input) {
        (void)project.add_offset(from, ModulatorSettingDestination{to, input}, 1.0);
    };
    const auto send = [&](const ModulationSource& from, const char* name) {
        (void)project.add_offset(from, CvLevelDestination{output(name)}, volt_for_volt);
    };
    const NoteValueSource gate{.track = keys, .value = NoteValue::gate};

    const ModulatorId lfo = project.add_lfo();
    project.set_lfo_rate(lfo, 0.7);
    Attenuverter over;
    over.channels[0] = {.level = -1.0, .turns_over = true};
    const ModulatorId attenuverter = project.add_module(over);
    const ModulatorId rectifier = project.add_module(Rectifier{});
    const ModulatorId quantizer = project.add_module(Quantizer{});
    patch(lfo, attenuverter, Attenuverter::channel);
    patch(ModuleOutput(attenuverter, Attenuverter::output(0)), rectifier, Rectifier::signal);
    patch(ModuleOutput(rectifier, Rectifier::positive), quantizer, Quantizer::signal);
    send(ModuleOutput(quantizer, Quantizer::pitch), "Pitch");

    const ModulatorId hold = project.add_module(Hold{});
    patch(lfo, hold, Hold::signal);
    patch(gate, hold, Hold::gates);
    send(hold, "Held");

    const ModulatorId bernoulli = project.add_module(BernoulliGate{});
    patch(gate, bernoulli, BernoulliGate::gates);
    for (const std::size_t side : {0U, 1U}) {
        const ModulatorId envelope = project.add_module(Segments::usual());
        project.set_gate(envelope, ModuleOutput(bernoulli, side));
        send(ModuleOutput(envelope, Segments::curve), side == 0 ? "A" : "B");
    }
}

} // namespace evenflow::test
