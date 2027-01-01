// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_changers.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::engine {

namespace {

bool is_pitch(int pitch) noexcept EVENFLOW_REALTIME
{
    return pitch >= 0 && pitch <= MidiNote::max_pitch;
}

} // namespace

void NoteChanger::process(std::span<const LiveMidiEvent> in, const NoteTime& time,
                          std::span<const double> settings,
                          NoteWriter& out) noexcept EVENFLOW_REALTIME
{
    if (time.halts) {
        chance_.start();
    }
    for (const LiveMidiEvent& event : in) {
        if (!event.message.is_note()) {
            out.control(event.message, event.frame);
            continue;
        }
        const std::uint8_t key = event.message.data1;
        if (const auto was = std::exchange(made_[key], std::nullopt)) {
            out.end(*was, event.frame, release_of(event));
        }
        if (!starts_note(event)) {
            continue;
        }
        out.press(key);
        const std::optional<Note> note =
            change({.pitch = key, .velocity = static_cast<double>(event.message.data2)}, settings);
        if (!note || !is_pitch(note->pitch)) {
            continue;
        }
        const auto pitch = static_cast<std::uint8_t>(note->pitch);
        const auto velocity = static_cast<std::uint8_t>(
            std::clamp<long>(std::lround(note->velocity), 1, MidiNote::max_velocity));
        if (out.start(pitch, velocity, event.frame, key, event.tune, event.ticks)) {
            made_[key] = pitch;
        }
    }
}

std::optional<NoteChanger::Note>
ScaleEffect::change(const Note& note, std::span<const double> settings) noexcept EVENFLOW_REALTIME
{
    using S = ScaleSetting;
    const Scale scale = scale_of(settings.subspan(S::scale));
    const auto more = static_cast<int>(std::lround(settings[S::transpose]));
    const bool before = settings[S::transpose_first] >= 0.5;
    int pitch = note.pitch + (before ? more : 0);
    if (!is_pitch(pitch)) {
        return std::nullopt;
    }
    if (!scale.has(pitch)) {
        if (settings[S::others] >= 0.5) {
            return std::nullopt;
        }
        pitch = nearest_in(scale, static_cast<std::uint8_t>(pitch));
    }
    return Note{.pitch = pitch + (before ? 0 : more), .velocity = note.velocity};
}

std::optional<NoteChanger::Note>
RandomEffect::change(const Note& note, std::span<const double> settings) noexcept
    EVENFLOW_REALTIME
{
    using S = NoteRandomSetting;
    // As many draws for each note, so that one setting does not change what another does.
    const bool drops = chance_.happens(settings[S::drop]);
    const bool moves = chance_.happens(settings[S::pitch_chance]);
    // From 1 to `most`, up or down.
    const auto away = [this](double most, double direction, bool from_zero) noexcept
                          EVENFLOW_REALTIME {
        const auto limit = static_cast<std::size_t>(std::max(0L, std::lround(most)));
        const std::size_t drawn = chance_.one_of(std::max<std::size_t>(1, limit + (from_zero ? 1 : 0)));
        const bool up = chance_.one_of(2) == 0;
        if (limit == 0) {
            return 0;
        }
        const int by = static_cast<int>(drawn) + (from_zero ? 0 : 1);
        const auto which = static_cast<std::size_t>(std::lround(direction));
        return which == S::upward || (which == S::both && up) ? by : -by;
    };
    const int by = away(settings[S::pitch], settings[S::pitch_direction], false);
    const int harder = away(settings[S::velocity], settings[S::velocity_direction], true);
    if (drops) {
        return std::nullopt;
    }
    Note made{.pitch = note.pitch, .velocity = note.velocity + harder};
    if (!moves || by == 0) {
        return made;
    }
    if (settings[S::in_scale] >= 0.5) {
        const auto moved = moved_in(scale_of(settings.subspan(S::scale)),
                                    static_cast<std::uint8_t>(note.pitch), by);
        made.pitch = moved.value_or(static_cast<std::uint8_t>(note.pitch));
    } else if (is_pitch(note.pitch + by)) {
        made.pitch += by;
    }
    return made;
}

std::optional<NoteChanger::Note>
VelocityEffect::change(const Note& note, std::span<const double> settings) noexcept
    EVENFLOW_REALTIME
{
    using S = VelocitySetting;
    if (settings[S::mode] >= 0.5) {
        return Note{.pitch = note.pitch, .velocity = settings[S::value]};
    }
    const double along = (note.velocity - 1.0) / (MidiNote::max_velocity - 1.0);
    const double bent = std::pow(along, std::exp2(-settings[S::curve] / 100.0 * 3.0));
    return Note{.pitch = note.pitch,
                .velocity = std::lerp(settings[S::low], settings[S::high], bent)};
}

} // namespace evenflow::engine
