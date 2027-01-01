// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_effect.hpp"

#include "arpeggiator_effect.hpp"
#include "chord_effect.hpp"
#include "note_changers.hpp"
#include "note_length_effect.hpp"

#include <limits>

namespace evenflow::engine {

bool NoteWriter::start(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                       std::uint8_t key, double tune, double ticks) noexcept EVENFLOW_REALTIME
{
    std::uint16_t& holds = holds_[pitch];
    if (holds == std::numeric_limits<std::uint16_t>::max()) {
        return false;
    }
    if (holds != 0 && started_at_[pitch] == frame) {
        ++holds; // together with the one that is there
        return true;
    }
    if (!tape_.has_room()) {
        return false;
    }
    if (holds != 0) {
        tape_.note_off(pitch, frame);
    }
    tape_.note_on(pitch, velocity, frame, {.tune = tune}, ticks);
    ++holds;
    sounding_.add(pitch);
    started_at_[pitch] = frame;
    made_from_[pitch] = key;
    keys_[key].tell(pitch, [&](const MidiMessage& message) noexcept EVENFLOW_REALTIME {
        tape_.control(message, frame);
    });
    return true;
}

void NoteWriter::control(const MidiMessage& message, std::uint32_t frame) noexcept
    EVENFLOW_REALTIME
{
    if (!message.is_note_expression()) {
        tape_.control(message, frame);
        return;
    }
    NoteExpression now = message.note_expression();
    const std::uint8_t key = now.pitch;
    keys_[key].take(now);
    sounding_.for_each([&](std::uint8_t pitch) noexcept EVENFLOW_REALTIME {
        if (made_from_[pitch] == key) {
            now.pitch = pitch;
            tape_.control(MidiMessage::note_expression(0, now), frame);
        }
    });
}

void NoteWriter::end(std::uint8_t pitch, std::uint32_t frame,
                     std::uint8_t release) noexcept EVENFLOW_REALTIME
{
    std::uint16_t& holds = holds_[pitch];
    if (holds != 0 && --holds == 0) {
        sounding_.remove(pitch);
        tape_.note_off(pitch, frame, release);
    }
}

std::unique_ptr<NoteEffect> make_note_effect(EffectKind kind)
{
    switch (kind) {
    case EffectKind::note_length:
        return std::make_unique<NoteLengthEffect>();
    case EffectKind::arpeggiator:
        return std::make_unique<ArpeggiatorEffect>();
    case EffectKind::chord:
        return std::make_unique<ChordEffect>();
    case EffectKind::scale:
        return std::make_unique<ScaleEffect>();
    case EffectKind::random:
        return std::make_unique<RandomEffect>();
    case EffectKind::velocity:
        return std::make_unique<VelocityEffect>();
    default:
        return nullptr;
    }
}

} // namespace evenflow::engine
