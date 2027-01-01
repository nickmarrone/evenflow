// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/note_voices.hpp>

namespace evenflow::engine {

void NoteVoices::begin_block() noexcept EVENFLOW_REALTIME
{
    events_size_ = 0;
    moved_size_ = 0;
    followed_before_ = followed_;
    for (std::size_t n = 0; n < count; ++n) {
        in_use_before_[n] = voices_[n].in_use;
    }
}

std::size_t NoteVoices::voice_for_new() const noexcept EVENFLOW_REALTIME
{
    // One that is free, else the one whose note ended longest ago, else the one held
    // longest (VOX-8).
    std::size_t best = 0;
    for (std::size_t n = 0; n < count; ++n) {
        const Voice& voice = voices_[n];
        if (!voice.in_use) {
            return n;
        }
        const Voice& so_far = voices_[best];
        const bool sooner = voice.held != so_far.held ? !voice.held
                            : voice.held              ? voice.began < so_far.began
                                                      : voice.ended < so_far.ended;
        if (sooner) {
            best = n;
        }
    }
    return best;
}

std::optional<NoteVoices::Place>
NoteVoices::note_on(Player player, std::uint8_t pitch, std::uint8_t velocity,
                    std::uint32_t frame, double tune) noexcept EVENFLOW_REALTIME
{
    note_off(player, pitch, frame);
    if (events_size_ + held_ + 2 > events_.size()) {
        return std::nullopt;
    }
    const std::size_t place = voice_for_new();
    Voice& voice = voices_[place];
    if (voice.in_use && voice.held) {
        --held_; // taken over: its end does nothing any more
    }
    voice = {.in_use = true,
             .held = true,
             .pitch = pitch,
             .velocity = velocity,
             .tune = tune,
             .random = draw(),
             .player = player,
             .began = ++moments_};
    ++held_;
    followed_ = place;
    put(place, frame, true);
    return Place{.voice = static_cast<std::uint8_t>(place), .began = voice.began, .tune = tune};
}

void NoteVoices::note_off(Player player, std::uint8_t pitch, std::uint32_t frame,
                          std::uint8_t release) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < count; ++n) {
        const Voice& voice = voices_[n];
        if (voice.in_use && voice.held && voice.player == player && voice.pitch == pitch) {
            end(n, frame, release);
            return; // a player holds a pitch once
        }
    }
}

void NoteVoices::express(Player player, const NoteExpression& now, std::uint32_t frame) noexcept
    EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < count; ++n) {
        Voice& voice = voices_[n];
        if (voice.in_use && voice.held && voice.player == player && voice.pitch == now.pitch) {
            voice.expression[static_cast<std::size_t>(now.kind)] = now.value;
            const std::size_t at = moved_size_ < moved_.size() ? moved_size_++ : moved_size_ - 1;
            moved_[at] = {.frame = frame,
                          .voice = static_cast<std::uint8_t>(n),
                          .kind = now.kind,
                          .value = now.value};
            return;
        }
    }
}

void NoteVoices::end_pitch(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < count; ++n) {
        if (voices_[n].in_use && voices_[n].held && voices_[n].pitch == pitch) {
            end(n, frame);
        }
    }
}

void NoteVoices::end_all(std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < count; ++n) {
        if (voices_[n].in_use && voices_[n].held) {
            end(n, frame);
        }
    }
}

void NoteVoices::end(std::size_t voice, std::uint32_t frame,
                     std::uint8_t release) noexcept EVENFLOW_REALTIME
{
    voices_[voice].release = static_cast<double>(release) / MidiNote::max_velocity;
    voices_[voice].held = false;
    voices_[voice].ended = ++moments_;
    voices_[voice].released_s = 0.0;
    --held_;
    put(voice, frame, false);
}

void NoteVoices::put(std::size_t voice, std::uint32_t frame, bool starts) noexcept
    EVENFLOW_REALTIME
{
    if (events_size_ < events_.size()) {
        events_[events_size_++] = {.frame = frame,
                                   .voice = static_cast<std::uint8_t>(voice),
                                   .starts = starts,
                                   .pitch = voices_[voice].pitch,
                                   .velocity = voices_[voice].velocity,
                                   .tune = voices_[voice].tune,
                                   .random = voices_[voice].random,
                                   .release = starts ? 0.0 : voices_[voice].release};
    }
}

void NoteVoices::clear() noexcept EVENFLOW_REALTIME
{
    voices_ = {};
    events_size_ = 0;
    moved_size_ = 0;
    held_ = 0;
    in_use_before_ = {};
    followed_.reset();
    followed_before_.reset();
}

void NoteVoices::end_block(double seconds, const std::bitset<count>& sounding) noexcept
    EVENFLOW_REALTIME
{
    for (std::size_t n = 0; n < count; ++n) {
        Voice& voice = voices_[n];
        if (!voice.in_use || voice.held) {
            continue;
        }
        voice.released_s += seconds;
        if (!sounding[n] || voice.released_s >= longest_release_s) {
            voice.in_use = false;
        }
    }
    if (!followed_ || voices_[*followed_].in_use) {
        return;
    }
    followed_.reset();
    for (std::size_t n = 0; n < count; ++n) {
        if (voices_[n].in_use && voices_[n].held
            && (!followed_ || voices_[n].began > voices_[*followed_].began)) {
            followed_ = n;
        }
    }
}

double NoteVoices::draw() noexcept EVENFLOW_REALTIME
{
    // SplitMix64: the same notes give the same values, in every render.
    random_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t mixed = random_;
    mixed = (mixed ^ (mixed >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    mixed = (mixed ^ (mixed >> 27U)) * 0x94D049BB133111EBULL;
    mixed ^= mixed >> 31U;
    return static_cast<double>(mixed >> 11U) * 0x1.0p-52 - 1.0;
}

} // namespace evenflow::engine
