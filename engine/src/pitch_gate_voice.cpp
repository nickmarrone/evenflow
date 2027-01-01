// SPDX-License-Identifier: AGPL-3.0-or-later

#include "pitch_gate_voice.hpp"

#include <algorithm>

namespace evenflow::engine {

double PitchGateVoice::pitch_volts(double note, const PitchGateDevice& settings,
                                   double bend) noexcept EVENFLOW_REALTIME
{
    const double semitones = note - static_cast<double>(settings.reference_note)
                             + static_cast<double>(settings.transpose)
                             + settings.fine_tune_cents / 100.0 + bend * settings.bend_range;
    return semitones / 12.0;
}

double PitchGateVoice::velocity_level(std::uint8_t velocity) noexcept EVENFLOW_REALTIME
{
    const int steps = std::clamp<int>(velocity, MidiNote::min_velocity, MidiNote::max_velocity)
                      - MidiNote::min_velocity;
    return static_cast<double>(steps)
           / static_cast<double>(MidiNote::max_velocity - MidiNote::min_velocity);
}

void PitchGateVoice::begin_block() noexcept EVENFLOW_REALTIME
{
    segment_count_ = 0;
    next_segment_ = 0;
    emptied_at_ = no_frame;
    if (next_bend_ < bend_count_) {
        bend_ = bends_[bend_count_ - 1].bend; // it was not rendered to there
    }
    bend_count_ = 0;
    next_bend_ = 0;
    if (next_moved_ < moved_count_) {
        expression_ = moved_[moved_count_ - 1].expression;
    }
    moved_count_ = 0;
    next_moved_ = 0;
}

void PitchGateVoice::add_segment(std::uint32_t frame, bool retrigger) noexcept EVENFLOW_REALTIME
{
    const Segment segment{.frame = frame,
                          .note = note_,
                          .velocity = velocity_,
                          .gate = held_count_ > 0,
                          .retrigger = retrigger,
                          .voice = voice_};
    // Full: the last takes the newest state, which is the one that counts.
    const std::size_t at = segment_count_ < segment_capacity ? segment_count_++
                                                             : segment_capacity - 1;
    segments_[at] = segment;
}

void PitchGateVoice::note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame,
                             NoteVoices::Place voice) noexcept EVENFLOW_REALTIME
{
    if (pitch > MidiNote::max_pitch) {
        return;
    }
    // A pitch is held once: pressed again, it moves to the end.
    std::size_t at = 0;
    while (at < held_count_ && held_[at].pitch != pitch) {
        ++at;
    }
    const bool was_held = held_count_ > 0;
    if (at < held_count_) {
        for (; at + 1 < held_count_; ++at) {
            held_[at] = held_[at + 1];
        }
        --held_count_;
    }
    held_[held_count_++] = Held{.pitch = pitch, .velocity = velocity, .voice = voice};
    note_ = pitch;
    velocity_ = velocity;
    voice_ = voice;
    express_from(at_rest, frame);
    // Moving straight from a note to this one: one was held, or one ended on
    // this very frame.
    const bool retrigger = was_held || emptied_at_ == static_cast<std::int32_t>(frame);
    add_segment(frame, retrigger);
}

void PitchGateVoice::note_off(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    std::size_t at = 0;
    while (at < held_count_ && held_[at].pitch != pitch) {
        ++at;
    }
    if (at == held_count_) {
        return; // not held
    }
    const bool was_last = at + 1 == held_count_;
    for (; at + 1 < held_count_; ++at) {
        held_[at] = held_[at + 1];
    }
    --held_count_;
    if (held_count_ == 0) {
        emptied_at_ = static_cast<std::int32_t>(frame);
    } else if (was_last) {
        // Back to the note before: the gate stays as it is (CV-16).
        note_ = held_[held_count_ - 1].pitch;
        velocity_ = held_[held_count_ - 1].velocity;
        voice_ = held_[held_count_ - 1].voice;
        express_from(held_[held_count_ - 1].expression, frame);
    }
    add_segment(frame, false);
}

bool PitchGateVoice::holds(std::uint8_t pitch) const noexcept EVENFLOW_REALTIME
{
    for (std::size_t at = 0; at < held_count_; ++at) {
        if (held_[at].pitch == pitch) {
            return true;
        }
    }
    return false;
}

void PitchGateVoice::forget_others() noexcept EVENFLOW_REALTIME
{
    if (held_count_ > 1) {
        held_.front() = held_[held_count_ - 1];
        held_count_ = 1;
    }
}

void PitchGateVoice::set_bend(double bend) noexcept EVENFLOW_REALTIME
{
    bend_ = std::clamp(bend, -1.0, 1.0);
    bend_count_ = 0;
    next_bend_ = 0;
}

void PitchGateVoice::bend_from(double bend, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    const std::size_t at = bend_count_ < bend_capacity ? bend_count_++ : bend_capacity - 1;
    bends_[at] = {.frame = frame, .bend = std::clamp(bend, -1.0, 1.0)};
}

void PitchGateVoice::express(const NoteExpression& now, std::uint32_t frame) noexcept
    EVENFLOW_REALTIME
{
    for (std::size_t at = 0; at < held_count_; ++at) {
        if (held_[at].pitch == now.pitch) {
            held_[at].expression[static_cast<std::size_t>(now.kind)] = now.value;
            if (at + 1 == held_count_) { // the one that is heard
                express_from(held_[at].expression, frame);
            }
        }
    }
}

void PitchGateVoice::express_from(const Expression& now, std::uint32_t frame) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t at = moved_count_ < moved_capacity ? moved_count_++ : moved_capacity - 1;
    moved_[at] = {.frame = frame, .expression = now};
}

void PitchGateVoice::silence() noexcept EVENFLOW_REALTIME
{
    held_count_ = 0;
    segment_count_ = 0;
    next_segment_ = 0;
    emptied_at_ = no_frame;
    out_gate_ = false;
    gap_left_ = 0;
}

void PitchGateVoice::render(std::uint32_t first, std::size_t count,
                            const PitchGateDevice& settings, std::uint32_t retrigger_frames,
                            double* pitch, double* gate, double* velocity, double* pressure,
                            double* slide,
                            NoteVoices::Place* played) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < count; ++n) {
        const std::uint64_t frame = std::uint64_t{first} + n;
        while (next_segment_ < segment_count_ && segments_[next_segment_].frame <= frame) {
            const Segment& segment = segments_[next_segment_++];
            out_note_ = segment.note;
            out_velocity_ = segment.velocity;
            out_voice_ = segment.voice;
            out_has_note_ = true;
            out_gate_ = segment.gate;
            if (!segment.gate) {
                gap_left_ = 0;
            } else if (segment.retrigger) {
                gap_left_ = retrigger_frames;
            }
        }
        while (next_bend_ < bend_count_ && bends_[next_bend_].frame <= frame) {
            bend_ = bends_[next_bend_++].bend;
        }
        while (next_moved_ < moved_count_ && moved_[next_moved_].frame <= frame) {
            expression_ = moved_[next_moved_++].expression;
        }
        const bool high = out_gate_ && gap_left_ == 0;
        if (gap_left_ > 0) {
            --gap_left_;
        }
        // Before the first note, the pitch is that of the reference note.
        pitch[n] =
            pitch_volts(out_has_note_ ? out_note_ + out_voice_.tune
                                      : static_cast<double>(settings.reference_note),
                        settings, bend_)
            + expression_[static_cast<std::size_t>(NoteExpressionKind::bend)] / 12.0;
        gate[n] = high ? 1.0 : 0.0;
        velocity[n] = velocity_level(out_velocity_);
        pressure[n] = expression_[static_cast<std::size_t>(NoteExpressionKind::pressure)];
        slide[n] = expression_[static_cast<std::size_t>(NoteExpressionKind::slide)];
        played[n] = out_voice_;
    }
}

} // namespace evenflow::engine
