// SPDX-License-Identifier: AGPL-3.0-or-later

#include "pitch_gate_voices.hpp"

#include <algorithm>

namespace evenflow::engine {

PitchGateVoices::PitchGateVoices(std::size_t count, VoiceAllocation allocation)
    : allocation_(allocation), voices_(count), began_(count, 0)
{
    last_played_by_.fill(no_voice);
}

void PitchGateVoices::take_over_from(const PitchGateVoices& before) noexcept EVENFLOW_REALTIME
{
    const std::size_t kept = std::min(voices_.size(), before.voices_.size());
    std::copy_n(before.voices_.begin(), kept, voices_.begin());
    std::copy_n(before.began_.begin(), kept, began_.begin());
    notes_ = before.notes_;
    turn_ = before.turn_ < voices_.size() ? before.turn_ : 0;
    last_played_by_ = before.last_played_by_;
    pedal_down_ = before.pedal_down_;
    by_pedal_ = before.by_pedal_;
    set_bend(before.bend_);
}

void PitchGateVoices::begin_block() noexcept EVENFLOW_REALTIME
{
    for (PitchGateVoice& voice : voices_) {
        voice.begin_block();
    }
}

std::size_t PitchGateVoices::free_from(std::size_t from) const noexcept EVENFLOW_REALTIME
{
    const std::size_t count = voices_.size();
    for (std::size_t n = 0; n < count; ++n) {
        const std::size_t at = (from + n) % count;
        if (voices_[at].held_count() == 0) {
            return at;
        }
    }
    return count;
}

std::size_t PitchGateVoices::voice_for(std::uint8_t pitch) const noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < voices_.size(); ++n) {
        if (voices_[n].holds(pitch)) {
            return n;
        }
    }
    const std::size_t last = last_played_by_[pitch];
    if (allocation_ == VoiceAllocation::reuse && last < voices_.size()
        && voices_[last].held_count() == 0) {
        return last;
    }
    const std::size_t free = free_from(allocation_ == VoiceAllocation::lowest ? 0 : turn_);
    if (free < voices_.size()) {
        return free;
    }
    // Every voice is busy: the one held longest (CV-16).
    return static_cast<std::size_t>(std::ranges::min_element(began_) - began_.begin());
}

void PitchGateVoices::note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                              NoteVoices::Place voice) noexcept EVENFLOW_REALTIME
{
    if (pitch > MidiNote::max_pitch) {
        return;
    }
    if (tuning_ != nullptr) {
        if (!tuning_->plays(pitch)) {
            return;
        }
        voice.tune += tuning_->offset(pitch);
    }
    by_pedal_[pitch] = false;
    const std::size_t to = voice_for(pitch);
    voices_[to].note_on(pitch, velocity, frame, voice);
    if (voices_.size() > 1) {
        voices_[to].forget_others();
    }
    began_[to] = ++notes_;
    turn_ = (to + 1) % voices_.size();
    last_played_by_[pitch] = static_cast<std::uint8_t>(to);
}

void PitchGateVoices::note_off(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    if (pitch > MidiNote::max_pitch) {
        return;
    }
    if (pedal_down_) {
        by_pedal_[pitch] = true;
        return;
    }
    for (PitchGateVoice& voice : voices_) {
        voice.note_off(pitch, frame); // nothing to a voice that does not hold it
    }
}

void PitchGateVoices::set_bend(double bend) noexcept EVENFLOW_REALTIME
{
    bend_ = bend;
    for (PitchGateVoice& voice : voices_) {
        voice.set_bend(bend);
    }
}

void PitchGateVoices::bend_from(double bend, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    bend_ = bend;
    for (PitchGateVoice& voice : voices_) {
        voice.bend_from(bend, frame);
    }
}

void PitchGateVoices::set_pedal(bool down, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    pedal_down_ = down;
    if (down || by_pedal_.none()) {
        return;
    }
    for (std::size_t pitch = 0; pitch < by_pedal_.size(); ++pitch) {
        if (by_pedal_[pitch]) {
            note_off(static_cast<std::uint8_t>(pitch), frame);
        }
    }
    by_pedal_.reset();
}

void PitchGateVoices::control(const MidiMessage& message, std::uint32_t frame) noexcept
    EVENFLOW_REALTIME
{
    if (message.is_note_expression()) {
        for (PitchGateVoice& voice : voices_) {
            voice.express(message.note_expression(), frame); // nothing if it does not hold it
        }
    } else if (message.is_pitch_bend()) {
        bend_from(message.bend(), frame);
    } else if (message.is_control_change() && message.data1 == MidiMessage::sustain_pedal) {
        set_pedal(message.data2 >= 64, frame);
    } else if (message.is_control_change() && message.data1 == MidiMessage::reset_controllers) {
        bend_from(0.0, frame);
        set_pedal(false, frame);
    }
}

void PitchGateVoices::silence() noexcept EVENFLOW_REALTIME
{
    pedal_down_ = false;
    by_pedal_.reset();
    for (PitchGateVoice& voice : voices_) {
        voice.silence();
    }
}

} // namespace evenflow::engine
