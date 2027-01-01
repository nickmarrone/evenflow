// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/midi_effect_clip.hpp>

#include "clip_nodes.hpp"
#include "midi_player.hpp"
#include "note_effects.hpp"
#include "track_notes.hpp"
#include "waiting_notes.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <utility>

namespace evenflow::engine {

namespace {

// It is played with a frame for each tick, so that nothing is rounded: that is so at this rate
// and tempo. What the effects are told of the time is the Project's.
constexpr TickRate frame_per_tick(161'280, Tempo::from_hundredths_of_bpm(12'000));
constexpr Tick block_ticks = ticks_per_quarter_note / 16;

struct Sounding {
    Tick start = 0;
    std::uint8_t velocity = 0; // 0: none
    std::vector<NoteCurves::Heard> told{};
};

} // namespace

MidiClip clip_through_effects(const Project& project, const Track& track, const MidiClip& clip)
{
    DestinationValues values;
    NoteEffects effects;
    for (const Device& device : track.devices) {
        if (!is_midi_effect(device)) {
            break;
        }
        effects.add(std::get<EffectDevice>(device), values);
    }
    effects.read_settings(values);

    MidiClipNode node = notes_node(project, clip, 0);
    node.loop = false;
    const Tick length = clip.region_end() - clip.start;
    const TimeSignature signature = project.time_signature();
    const double seconds_per_tick =
        60.0 / (project.tempo().bpm() * static_cast<double>(ticks_per_quarter_note));

    // Large, and only for as long as this takes.
    const auto player = std::make_unique<MidiPlayer>();
    const auto notes = std::make_unique<TrackNotes>();
    const auto waiting = std::make_unique<WaitingNotes>();
    NotePreviews previews;
    NoteTape tape;
    tape.prepare();
    const NoteOutputs out{.ports = {}, .instruments = {}, .pitch_gates = {}, .tape = &tape};
    player->set_groove_amount(project.groove_amount());

    std::vector<MidiNote> made;
    std::array<Sounding, MidiNote::max_pitch + 1U> sounding{};
    const auto end = [&](std::uint8_t pitch, Tick at,
                         std::uint8_t release = MidiNote::usual_release) {
        const Sounding was = std::exchange(sounding[pitch], {});
        if (was.velocity != 0 && at > was.start) {
            made.push_back({.pitch = pitch,
                            .start = clip.start + was.start,
                            .length = at - was.start,
                            .velocity = was.velocity,
                            .release = release,
                            .curves = NoteCurves::heard(was.told)});
        }
    };
    for (Tick at = 0; at < length; at += block_ticks) {
        const Tick to = std::min(at + block_ticks, length);
        const auto frames = static_cast<std::uint32_t>(to - at);
        const TransportBlock block(true, {.tick = at}, frame_per_tick, frames, at, to,
                                   {.starts = at == 0});
        tape.begin_block();
        {
            BlockNotes played(*notes, previews, LiveNotes({}, {}), {}, {}, out, false, *waiting);
            if (at == 0) {
                player->start(clip.id, node, 0, 0, played);
            }
            player->render(block, at, to, node, played);
            played.finish(frames);
        }
        const NoteTime time{.frames = frames,
                            .seconds_per_frame = seconds_per_tick,
                            .ticks_per_frame = 1.0,
                            .ticks_per_bar = signature.ticks_per_bar(),
                            .playing = true,
                            .halts = at == 0,
                            .tick = static_cast<double>(at),
                            .first_bar = 0};
        for (const LiveMidiEvent& event : effects.run(tape.events(), time)) {
            const std::uint8_t pitch = event.message.data1;
            if (event.message.is_note_expression() && sounding[pitch].velocity != 0) {
                const Tick since = at + event.frame - sounding[pitch].start;
                sounding[pitch].told.push_back(
                    {.tick = since,
                     .seconds = static_cast<double>(since) * seconds_per_tick,
                     .now = event.message.note_expression()});
            }
            if (!event.message.is_note()) {
                continue; // the clip's curves stay as they are
            }
            end(pitch, at + event.frame, release_of(event));
            if (starts_note(event)) {
                sounding[pitch] = {.start = at + event.frame,
                                   .velocity = event.message.data2,
                                   .told = {}};
            }
        }
    }
    for (std::uint8_t pitch = 0; pitch < sounding.size(); ++pitch) {
        end(pitch, length);
    }
    std::ranges::sort(made, note_order);

    MidiClip through = clip;
    through.notes = std::move(made);
    through.groove.reset(); // it is in them
    return through;
}

std::size_t Project::notes_to_clip(TrackId track, std::size_t scene)
{
    const MidiClip* const clip = slot(track, scene).clip.midi();
    const Track& of = this->track(track);
    if (clip == nullptr) {
        throw std::invalid_argument("Project: the Slot holds no MIDI clip");
    }
    if (instrument_place(of.devices) == 0) {
        throw std::invalid_argument("Project: the track has no MIDI effects");
    }
    MidiClip made = clip_through_effects(*this, of, *clip);
    made.id = ClipId{new_id()};
    std::size_t below = scene + 1;
    while (below < of.slots.size() && !of.slots[below].empty()) {
        ++below;
    }
    if (below == of.slots.size()) {
        (void)add_scene();
    }
    slot(track, below).clip = std::move(made);
    return below;
}

} // namespace evenflow::engine
