// SPDX-License-Identifier: AGPL-3.0-or-later

#include "clip_nodes.hpp"

#include "next_action_node.hpp"
#include "slice_voice.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>
#include <variant>

namespace evenflow::engine {
namespace {

// `frames` of a file at rate `from`, as frames at rate `to`, no more than
// `limit`.
std::size_t frames_at_rate(std::size_t frames, std::uint32_t from, std::uint32_t to,
                           std::size_t limit) noexcept
{
    if (from == to) {
        return std::min(frames, limit);
    }
    const auto scaled = std::llround(static_cast<double>(frames) * static_cast<double>(to)
                                     / static_cast<double>(from));
    return std::min(static_cast<std::size_t>(scaled), limit);
}

// What clips with no media play (AUD-50): about a second of silence. Every
// graph shares the one buffer, because a playing clip goes on through an edit
// only if the new graph holds the same audio for it (AudioPlayer::follow()).
const std::shared_ptr<const AudioData>& offline_silence()
{
    static const auto silence = std::make_shared<const AudioData>(
        48'000, std::vector<std::vector<float>>(1, std::vector<float>(48'000)));
    return silence;
}

// What plays from a recording into a Slot until its clip is in the Project.
ClipNode recording_node(const std::shared_ptr<SlotRecording>& recording,
                        const LaunchQuantization& quantization)
{
    ClipNode node;
    node.id = recording->wanted().clip;
    node.launch_quantization = quantization;
    if (recording->has_sound()) {
        AudioClipNode sound;
        sound.audio = recording->head();
        sound.settings.stretch = &recording->plan(); // the node keeps that
        node.content = std::move(sound);
    } else {
        node.content = MidiClipNode{.notes = recording->notes,
                                    .controllers = recording->controllers,
                                    .loop = true,
                                    .open_loop_end = &recording->loop_end()};
    }
    node.recording = recording;
    return node;
}

// `begins`: where in it a groove begins (GRV-7).
MidiClipNode notes_of(const Project& project, const MidiClip& clip, Tick begins)
{
    const bool loops = clip.loop && clip.loop_end() > clip.loop_begin();
    PlayedNotes played =
        loops ? played_notes(clip.notes, std::min(clip.start, clip.loop_begin()), clip.loop_end())
              : played_notes(clip.notes, clip.start, clip.region_end());
    std::vector<NoteMove> moves;
    const Groove* const groove = clip.groove ? project.groove(clip.groove->groove) : nullptr;
    if (groove != nullptr) {
        moves = grooved(played, *groove, *clip.groove, begins);
    }
    const Tick reach = reach_of(moves);
    return MidiClipNode{.notes = std::move(played.notes),
                        .odds = std::move(played.odds),
                        .moves = std::move(moves),
                        .reach = reach,
                        .controllers = clip.controllers,
                        .start = clip.start,
                        .region_end = clip.region_end(),
                        .loop = loops,
                        .loop_begin = clip.loop_begin(),
                        .loop_end = clip.loop_end()};
}

} // namespace

AudioClipNode ClipCompiler::sound_of(const Track& track, const AudioClip& clip,
                                     Tick groove_begins) const
{
    // The clip's region is in frames of its file; the audio the
    // graph plays may be at another rate.
    const auto [audio, turned] = select_(clip);
    const AudioData& played = *audio;
    const auto frames_here = [&](std::size_t frames) {
        return frames_at_rate(frames, clip.audio->sample_rate(), played.sample_rate(),
                              played.frames());
    };
    // A stretched clip plays by its Anchors, in ticks (AUD-11).
    std::shared_ptr<const StretchPlan> plan;
    if (clip.stretch && !clip.anchors.empty()) {
        const Tick end = clip.region_end_tick();
        const Tick loop_start = clip.loop_start.value_or(clip.start_tick);
        const Tick loop_length = clip.loop_length.value_or(end - loop_start);
        const bool loops = clip.loop && loop_length > 0;
        const double frame_scale = static_cast<double>(played.sample_rate())
                                   / static_cast<double>(clip.audio->sample_rate());
        StretchPlan made{
            .stretchers = clip.stretch_mode == StretchMode::high_quality && stretchers_
                              ? stretchers_(track.id,
                                           {.scale = clip.sounding_pitch_scale(),
                                            .preserve_formants =
                                                clip.sounding_pitch_scale() != 1.0
                                                && clip.preserve_formants})
                              : nullptr,
            .map = AnchorMap(clip.anchors,
                             frame_scale,
                             frames_per_tick(played.sample_rate(), clip.source_tempo),
                             played.sample_rate()),
            .start_tick = static_cast<double>(clip.start_tick),
            .end_tick = static_cast<double>(end),
            .loop = loops,
            .loop_start_tick = static_cast<double>(loop_start),
            .loop_end_tick = static_cast<double>(loop_start + loop_length),
            .pitch_scale = clip.sounding_pitch_scale()};
        if (clip.stretch_mode == StretchMode::slices && made.start_tick < made.end_tick) {
            made.slices = std::make_shared<const SlicePlan>(
                slice(clip, made, frame_scale, played.frames(), played.sample_rate(),
                      clip.groove ? project_.groove(clip.groove->groove) : nullptr,
                      groove_begins));
        }
        plan = std::make_shared<const StretchPlan>(std::move(made));
    }
    return AudioClipNode{.audio = audio,
                         .turned = turned,
                         .settings = {.start = frames_here(clip.start),
                                      .end = frames_here(clip.region_end()),
                                      .gain = db_to_gain(clip.gain_db),
                                      .declick_in = clip.declick,
                                      .declick_out = clip.declick,
                                      .stretch = plan.get()},
                         .plan = plan};
}

std::vector<ClipNode>
ClipCompiler::grid(const Track& track,
                   std::span<const std::shared_ptr<SlotRecording>> recordings) const
{
    std::vector<ClipNode> nodes;
    const auto add = [&](const auto& clip, auto content) {
        nodes.push_back(ClipNode{.id = clip.id,
                                 .active = clip.active,
                                 .launch_quantization = clip.launch_quantization.value_or(
                                     project_.launch_quantization()),
                                 .launch_mode = clip.launch_mode,
                                 .legato = clip.legato,
                                 .velocity_to_volume = clip.velocity_to_volume,
                                 .content = std::move(content)});
    };
    for (const Slot& slot : track.slots) {
        if (slot.clip.midi()) {
            add(*slot.clip.midi(), notes_of(project_, *slot.clip.midi(), slot.clip.midi()->start));
        }
        if (slot.clip.audio() && slot.clip.audio()->offline()) {
            // A clip whose media is away plays silence (AUD-50): a clip like any other, so it
            // launches, stops and is replaced as one, over a shared buffer of silence made
            // here, not on the audio thread (RT-1).
            const std::shared_ptr<const AudioData>& silence = offline_silence();
            add(*slot.clip.audio(), AudioClipNode{.audio = silence,
                                                  .settings = {.start = 0,
                                                               .end = silence->frames(),
                                                               .gain = 1.0,
                                                               .declick_in = false,
                                                               .declick_out = false,
                                                               .stretch = nullptr},
                                                  .plan = nullptr});
        } else if (slot.clip.audio()) {
            add(*slot.clip.audio(), sound_of(track, *slot.clip.audio(), slot.clip.audio()->start_tick));
        }
    }
    // Last, for the Scenes know the others by their places.
    for (const std::shared_ptr<SlotRecording>& recording : recordings) {
        if (recording->wanted().track != track.id) {
            continue;
        }
        const auto there = std::ranges::find(nodes, recording->wanted().clip, &ClipNode::id);
        if (there == nodes.end() && !recording->in_project) {
            nodes.push_back(recording_node(recording, project_.launch_quantization()));
        } else if (auto* const audio =
                       there != nodes.end() ? std::get_if<AudioClipNode>(&there->content)
                                            : nullptr) {
            audio->from_memory = recording->head().get();
        }
    }
    compile_next_actions(project_, track, nodes);
    return nodes;
}

TimelineRuns ClipCompiler::timeline(const Track& track) const
{
    TimelineRuns timeline;
    const std::vector<TimelineClip> joined = joined_clips(track.timeline, project_.tempo_map());
    const std::vector<CrossfadedClip> crossfades = with_crossfades(joined, project_.tempo_map());
    for (std::size_t n = 0; n < crossfades.size(); ++n) {
        const CrossfadedClip& crossfaded = crossfades[n];
        const TimelineClip& placed = crossfaded.clip;
        TimelineRun run;
        run.crossfade = crossfaded.over;
        run.shape = crossfaded.shape;
        run.clip.id = placed.id();
        run.start = placed.position;
        if (placed.clip.midi()) {
            run.clip.content = notes_of(project_, *placed.clip.midi(),
                                        placed.clip.midi()->start - placed.position);
        } else {
            AudioClipNode audio = sound_of(
                track, *placed.clip.audio(), placed.clip.audio()->start_tick - placed.position);
            if (audio.plan != nullptr && !audio.plan->loop) {
                // It ends on the sample that is decided on, fading out from there
                // (TLN-7).
                StretchPlan endless = *audio.plan;
                endless.end_tick = 1.0e12;
                audio.plan = std::make_shared<const StretchPlan>(std::move(endless));
                audio.settings.stretch = audio.plan.get();
            }
            audio.settings.declick_in = placed.clip.audio()->declick && placed.fade_in.length == 0
                                        && crossfaded.over == 0;
            audio.settings.declick_out = placed.clip.audio()->declick && placed.fade_out.length == 0
                                         && !crossfaded.gives_way;
            // In frames of the audio that is played, as the region is.
            const double scale =
                placed.by_ticks() ? 1.0
                                  : static_cast<double>(audio.audio->sample_rate())
                                        / static_cast<double>(placed.clip.audio()->audio->sample_rate());
            audio.settings.fades = {
                .in = static_cast<double>(placed.fade_in.length) * scale,
                .out = static_cast<double>(placed.fade_out.length) * scale,
                .total = static_cast<double>(placed.plays_for()) * scale,
                .in_curve = placed.fade_in.curve,
                .out_curve = placed.fade_out.curve};
            run.clip.content = std::move(audio);
        }
        const auto* const audio = std::get_if<AudioClipNode>(&run.clip.content);
        if (audio == nullptr || audio->settings.stretch != nullptr) {
            run.end = placed.position + placed.plays_for();
        }
        run.clip.pieces = pieces_of(track.timeline, joined[n], placed, project_.tempo_map());
        timeline.add(std::move(run));
    }
    timeline.finish();
    return timeline;
}

} // namespace evenflow::engine
