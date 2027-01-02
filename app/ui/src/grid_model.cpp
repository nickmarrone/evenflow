// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/slot_notes.hpp>
#include <evenflow/app/slot_recorder.hpp>
#include <evenflow/app/status_text.hpp>

#include "timeline_loop.hpp"

#include "positions.hpp"

#include <evenflow/engine/timeline_edit.hpp>
#include <evenflow/engine/next_outcome.hpp>
#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/midi_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <filesystem>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace evenflow::app {

namespace {

using engine::LaunchQuantization;
using engine::QuantizationGrid;

constexpr QuantizationGrid quantization_grids[] = {
    QuantizationGrid::eight_bars,   QuantizationGrid::four_bars,
    QuantizationGrid::two_bars,     QuantizationGrid::one_bar,
    QuantizationGrid::half_note,    QuantizationGrid::quarter_note,
    QuantizationGrid::eighth_note,  QuantizationGrid::sixteenth_note,
    QuantizationGrid::thirty_second_note,
};

} // namespace

const std::vector<NamedColour>& colour_choices()
{
    static const std::vector<NamedColour> choices{
        {"Red", {220, 60, 60}},    {"Orange", {235, 140, 40}}, {"Yellow", {220, 200, 50}},
        {"Green", {70, 170, 80}},  {"Teal", {50, 170, 170}},   {"Blue", {70, 110, 210}},
        {"Purple", {140, 90, 200}}, {"Pink", {220, 100, 160}}, {"Grey", {130, 130, 130}},
    };
    return choices;
}

std::vector<LaunchQuantization> launch_quantization_choices()
{
    std::vector<LaunchQuantization> choices{LaunchQuantization::none()};
    for (const bool triplet : {false, true}) {
        for (const QuantizationGrid grid : quantization_grids) {
            choices.push_back({.grid = grid, .triplet = triplet});
        }
    }
    return choices;
}

std::string launch_mode_name(engine::LaunchMode mode)
{
    switch (mode) {
    case engine::LaunchMode::trigger: return "Trigger";
    case engine::LaunchMode::gate: return "Gate";
    case engine::LaunchMode::toggle: return "Toggle";
    case engine::LaunchMode::repeat: return "Repeat";
    }
    return {};
}

std::string launch_quantization_name(LaunchQuantization quantization)
{
    std::string name;
    switch (quantization.grid) {
    case QuantizationGrid::none: return "None";
    case QuantizationGrid::eight_bars: name = "8 bars"; break;
    case QuantizationGrid::four_bars: name = "4 bars"; break;
    case QuantizationGrid::two_bars: name = "2 bars"; break;
    case QuantizationGrid::one_bar: name = "1 bar"; break;
    case QuantizationGrid::half_note: name = "1/2"; break;
    case QuantizationGrid::quarter_note: name = "1/4"; break;
    case QuantizationGrid::eighth_note: name = "1/8"; break;
    case QuantizationGrid::sixteenth_note: name = "1/16"; break;
    case QuantizationGrid::thirty_second_note: name = "1/32"; break;
    }
    return quantization.triplet ? name + " triplet" : name;
}

GridModel::GridModel(ProjectEditor& editor, engine::Engine& engine)
    : editor_(editor), project_(editor.project()), engine_(engine)
{
    // The engine may still know a track of the Project open before.
    select(Target::none);
}

std::string GridModel::track_name(std::size_t track) const
{
    return project_.tracks().at(track).name;
}

bool GridModel::is_midi_track(std::size_t track) const
{
    return project_.tracks().at(track).kind == engine::TrackKind::midi;
}

bool GridModel::is_group(std::size_t track) const
{
    return project_.tracks().at(track).kind == engine::TrackKind::group;
}

bool GridModel::is_return(std::size_t track) const
{
    return project_.tracks().at(track).kind == engine::TrackKind::return_track;
}

std::vector<std::size_t> GridModel::groups_over(std::size_t track) const
{
    std::vector<std::size_t> groups;
    if (is_group(track)) {
        groups.push_back(track);
    }
    for (auto around = project_.tracks().at(track).group; around;
         around = project_.track(*around).group) {
        groups.insert(groups.begin(), track_position(*around).value());
    }
    return groups;
}

bool GridModel::is_folded(std::size_t track) const
{
    return project_.is_folded(track_id(track));
}

void GridModel::fold(std::size_t track, bool folded)
{
    if (is_group(track)) {
        project_.set_folded(track_id(track), folded);
        select_shown();
    }
}

void GridModel::select_shown()
{
    // The Group that stands for a track: the outermost folded one around it.
    const auto shown = [this](engine::TrackId track) {
        for (const std::size_t group : groups_over(track_position(track).value())) {
            if (is_folded(group)) {
                return track_id(group);
            }
        }
        return track;
    };
    const Selection now = selection();
    if (now.kind == Selection::Kind::track) {
        std::vector<engine::TrackId> tracks;
        for (const engine::TrackId track : selected_track_ids()) {
            if (const auto stands = shown(track);
                std::ranges::find(tracks, stands) == tracks.end()) {
                tracks.push_back(stands);
            }
        }
        if (tracks != selected_track_ids()) {
            select_track_ids(std::move(tracks));
        }
    } else if (now.kind == Selection::Kind::clip || now.kind == Selection::Kind::empty_slot) {
        if (const auto stands = shown(selected_track_); stands != selected_track_) {
            select_slot(track_position(stands).value(), now.scene);
        }
    }
}

std::vector<GridModel::SceneEffect> GridModel::scene_effects(std::size_t scene) const
{
    std::vector<SceneEffect> effects;
    for (std::size_t track = 0; track < project_.tracks().size(); ++track) {
        if (is_group(track) || is_return(track)) {
            continue;
        }
        const engine::Track& column = project_.tracks()[track];
        SceneEffect effect{.track = track};
        if (const auto playing = engine_.playback(column.id).clip) {
            if (const auto place = project_.find_clip(*playing)) {
                effect.now = place->basics().name;
            }
        }
        const bool plays = !effect.now.empty();
        const engine::Slot& slot = column.slots.at(scene);
        const bool filled = !slot.empty();
        const bool active = filled && slot.clip->active;
        if (filled && active) {
            effect.does = SceneEffect::Does::starts;
            effect.clip = slot.clip->name;
        } else if (plays) {
            effect.does = !filled && slot.stop_mark ? SceneEffect::Does::stops
                                                    : SceneEffect::Does::plays_on;
        }
        effects.push_back(std::move(effect));
    }
    return effects;
}

bool GridModel::holds_clip(std::size_t track, std::size_t scene) const
{
    return !is_group(track) && !project_.tracks().at(track).slots.at(scene).empty();
}

GridModel::SlotView GridModel::slot(std::size_t track, std::size_t scene) const
{
    const engine::Track& column = project_.tracks().at(track);
    if (is_group(track)) {
        SlotView view;
        std::size_t clips = 0;
        std::size_t playing = 0;
        for (std::size_t inner = track + 1; inner < project_.track_end(track); ++inner) {
            if (is_group(inner)) {
                continue; // what it holds comes next
            }
            const SlotView one = slot(inner, scene);
            clips += one.filled ? 1 : 0;
            playing += one.playing ? 1 : 0;
            view.pending = view.pending || one.pending;
        }
        view.playing = playing > 0;
        view.filled = clips > 0;
        if (view.filled) {
            view.name = playing > 0
                            ? std::to_string(playing) + " of " + std::to_string(clips) + " on"
                            : std::to_string(clips) + (clips == 1 ? " clip" : " clips");
            view.colour = column.colour;
        }
        return view;
    }
    const engine::Slot& holds = column.slots.at(scene);
    SlotView view;
    if (holds.empty()) {
        view.stop_mark = holds.stop_mark && !is_return(track);
        show_recording(view, track, scene);
        return view;
    }
    const engine::ClipId id = holds.clip->id;
    view = {.filled = true, .name = holds.clip->name, .colour = holds.clip->colour};
    view.launch_mode = holds.clip->launch_mode;
    view.next_action = holds.clip->next_action.on;
    view.active = holds.clip->active;
    view.frozen = column.frozen && holds.clip->frozen.has_value();
    if (notes_ != nullptr && notes_->can_add(column.id, scene)) {
        view.adds_notes = notes_->adds(column.id, scene);
    }
    if (const engine::AudioClip* const clip = holds.clip.audio()) {
        view.reversed = clip->reversed.has_value();
        if (clip->offline()) {
            view.offline = true;
            view.offline_file = clip->file;
            view.offline_reason = clip->fault ? clip->fault->message
                                              : "\"" + engine::utf8(clip->file) + "\" is offline";
        }
    }
    if (!view.colour) {
        view.colour = column.colour;
    }
    const engine::TrackPlayback playback = engine_.playback(column.id);
    view.pending = playback.pending == id;
    view.playing = playback.clip == id;
    const engine::TimeSignature signature = engine_.transport().state().meter.signature;
    if (view.pending && playback.pending_left) {
        view.pending_left = time_left(*playback.pending_left, signature);
    }
    if (view.playing && playback.stop_left) {
        view.stop_left = time_left(*playback.stop_left, signature);
    }
    if (view.playing && playback.next_left) {
        // A beat that has begun counts, so that it says 0.1 until it is due.
        const engine::Tick beat = signature.ticks_per_beat();
        const engine::Tick beats = (*playback.next_left + beat - 1) / beat;
        view.next_left = std::to_string(beats / signature.numerator) + "."
                         + std::to_string(beats % signature.numerator);
    }
    // An offline clip plays silence, at the start, until the engine stops it.
    view.progress = view.playing && !view.offline ? playback.progress : 0.0;
    return view;
}

namespace {

[[nodiscard]] std::optional<std::size_t> position_of(const engine::Track& track,
                                                     std::optional<engine::ClipId> clip)
{
    for (std::size_t scene = 0; clip && scene < track.slots.size(); ++scene) {
        const engine::Slot& slot = track.slots[scene];
        if (!slot.empty() && slot.clip->id == *clip) {
            return scene;
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::string name_of(const engine::Slot& slot)
{
    return slot.empty() ? std::string() : slot.clip->name;
}
[[nodiscard]] std::string name_of(const engine::TimelineClip& clip)
{
    return clip.clip->name;
}
[[nodiscard]] std::string name_of(const engine::Track& track, std::optional<engine::ClipId> clip)
{
    if (const auto scene = position_of(track, clip)) {
        return name_of(track.slots[*scene]);
    }
    const auto placed = std::ranges::find_if(
        track.timeline, [&clip](const engine::TimelineClip& one) { return one.id() == clip; });
    return placed != track.timeline.end() ? name_of(*placed) : std::string();
}

// The next clip that starts on its Timeline, and how long that is from now, round the loop
// too (UI-128).
struct Start {
    engine::Tick left = 0;
    std::string clip;
};
[[nodiscard]] std::optional<Start> next_start(const engine::Project& project,
                                              const engine::Track& track, engine::Tick now)
{
    const engine::LoopRange loop = project.loop_range();
    // One that goes on with what plays, as after a split, is no change (TLN-8).
    const auto from = [&](engine::Tick tick) {
        return std::ranges::find_if(track.timeline, [&](const engine::TimelineClip& clip) {
            if (clip.position < tick
                || !clip.clip->active) {
                return false;
            }
            const engine::TimelineClip* const before =
                &clip != track.timeline.data() ? &clip - 1 : nullptr;
            return clip.position == loop.start || before == nullptr
                   || !engine::plays_on_into(*before, clip, project.tempo_map());
        });
    };
    const bool comes_round = project.loops() && now < loop.end;
    auto next = from(now + 1);
    if (next != track.timeline.end() && (!comes_round || next->position < loop.end)) {
        return Start{next->position - now, name_of(*next)};
    }
    next = comes_round ? from(loop.start) : track.timeline.end();
    if (next == track.timeline.end() || next->position >= loop.end) {
        return std::nullopt;
    }
    return Start{loop.end - now + next->position - loop.start, name_of(*next)};
}

} // namespace

namespace {

// What comes of a recording into a Slot, and when: it begins, or it has the length that was set
// (UI-101, UI-153).
std::optional<std::pair<engine::Tick, std::string>>
change_of(const std::optional<SlotRecorder::Now>& records)
{
    if (!records) {
        return std::nullopt;
    }
    if (records->state == SlotRecorder::State::waits) {
        return records->left ? std::optional(std::pair(*records->left, std::string("records")))
                             : std::nullopt;
    }
    const std::string then = records->then_stops ? "Stop" : "plays";
    if (records->left) {
        return std::pair(*records->left, then);
    }
    if (records->wanted > 0) {
        return std::pair(records->wanted - records->length, then);
    }
    return std::nullopt;
}

} // namespace

std::optional<GridModel::WaitingAction> GridModel::waiting_action(std::size_t track) const
{
    if (track >= project_.tracks().size()) {
        return std::nullopt;
    }
    const engine::Track& column = project_.tracks()[track];
    const engine::TrackPlayback playback = engine_.playback(column.id);
    if (slots_ != nullptr) {
        if (const auto change = change_of(slots_->on(column.id))) {
            return WaitingAction{
                time_left(change->first, engine_.transport().state().meter.signature),
                change->second};
        }
    }
    const auto scene = position_of(column, playback.clip);
    const auto outcome = scene ? engine::next_outcome(project_, column, *scene) : std::nullopt;
    if (!outcome || !playback.next_left) {
        return std::nullopt;
    }
    const engine::TimeSignature signature = engine_.transport().state().meter.signature;
    WaitingAction waiting{time_left(*playback.next_left, signature), {}};
    using Kind = engine::NextOutcome::Kind;
    switch (outcome->kind) {
    case Kind::play_on: waiting.coming = "Plays on"; break;
    case Kind::stop: waiting.coming = "Stop"; break;
    case Kind::launch: waiting.coming = name_of(column.slots[outcome->scene]); break;
    case Kind::by_chance: {
        // Drawn already, and told within the last bar (NEXT-7): then what waits comes at the
        // same time, as a launch by hand need not.
        const engine::Tick same = signature.ticks_per_beat() / 32;
        const bool told = playback.pending_left
                          && *playback.pending_left <= *playback.next_left + same
                          && *playback.pending_left >= *playback.next_left - same;
        waiting.coming = told ? name_of(column, playback.pending) : "By chance";
        break;
    }
    }
    return waiting;
}

std::optional<GridModel::NextChange> GridModel::next_change() const
{
    std::optional<NextChange> next;
    engine::Tick soonest = 0;
    const engine::TransportState transport = engine_.transport().state();
    const engine::TimeSignature signature = transport.meter.signature;
    // Blocks report one after the other: a difference this small is none.
    const engine::Tick same = signature.ticks_per_beat() / 32;
    for (std::size_t track = 0; track < project_.tracks().size(); ++track) {
        if (is_group(track) || is_return(track)) {
            continue;
        }
        const engine::Track& column = project_.tracks()[track];
        const engine::TrackPlayback playback = engine_.playback(column.id);
        std::optional<SlotRecorder::Now> records;
        if (slots_ != nullptr) {
            records = slots_->on(column.id);
        }
        // What waits by hand goes before what comes by itself (NEXT-8).
        std::optional<engine::Tick> left = playback.stop_left;
        std::string what = "Stop";
        if (playback.pending_left) {
            left = playback.pending_left;
            what = name_of(column, playback.pending);
        } else if (!left && playback.next_left) {
            left = playback.next_left;
            what = "Next Action";
        }
        if (const auto change = change_of(records); change && (!left || *left >= change->first)) {
            left = change->first;
            what = change->second;
        }
        if (playback.back_left) {
            left = playback.back_left;
            what = "Back to Timeline";
        } else if (!left && !playback.with_grid && transport.playing) {
            if (const auto start = next_start(project_, column, transport.tick)) {
                left = start->left;
                what = start->clip;
            }
        }
        if (!left) {
            continue;
        }
        if (next && *left <= soonest + same && *left >= soonest - same) {
            ++next->others;
        } else if (!next || *left < soonest) {
            soonest = *left;
            next = NextChange{time_left(*left, signature), track, what, 0,
                              name_of(column, playback.clip), what};
            if (const auto waiting = waiting_action(track); what == "Next Action" && waiting) {
                next->coming = waiting->coming;
            }
        }
    }
    return next;
}

GridModel::Side GridModel::side(std::size_t track) const
{
    Side side;
    if (track >= project_.tracks().size()) {
        return side;
    }
    const engine::TimeSignature signature = engine_.transport().state().meter.signature;
    std::optional<engine::Tick> soonest;
    for (std::size_t inner = track; inner < project_.track_end(track); ++inner) {
        if (is_group(inner) || is_return(inner)) {
            continue;
        }
        const engine::Track& column = project_.tracks()[inner];
        const engine::TrackPlayback playback = engine_.playback(column.id);
        const bool clips = !column.timeline.empty();
        side.on_timeline |= clips;
        side.with_grid |= playback.with_grid && (clips || inner == track);
        if (inner == track) {
            side.plays = name_of(column, playback.clip);
        }
        if (playback.back_left && clips) {
            soonest = std::min(soonest.value_or(*playback.back_left), *playback.back_left);
        }
    }
    if (soonest) {
        side.back_left = time_left(*soonest, signature);
    }
    return side;
}

bool GridModel::uses_timeline() const
{
    return std::ranges::any_of(project_.tracks(),
                               [](const engine::Track& track) { return !track.timeline.empty(); });
}

bool GridModel::any_can_go_back() const
{
    return std::ranges::any_of(project_.tracks(), [this](const engine::Track& track) {
        return !track.timeline.empty() && engine_.playback(track.id).with_grid;
    });
}

void GridModel::back_to_timeline(std::size_t track)
{
    if (track < project_.tracks().size()) {
        (void)engine_.back_to_timeline(track_id(track));
    }
}

void GridModel::all_back_to_timeline()
{
    (void)engine_.back_to_timeline();
}

std::string GridModel::import_file(std::size_t track, std::size_t scene,
                                   const std::filesystem::path& file, Gesture gesture)
{
    if (is_group(track)) {
        return "A Group holds no clips: put the file on a track.";
    }
    if (is_return(track)) {
        return "A Return holds no clips: put the file on a track.";
    }
    std::string refused = why_not_there(track, scene);
    if (!refused.empty()) {
        return refused;
    }
    try {
        refused = editor_.edit("Import File", [&] {
            const engine::Track& column = project_.tracks().at(track);
            if (column.kind == engine::TrackKind::midi) {
                (void)project_.import_midi_file(column.id, scene, file, midi_files_);
            } else {
                (void)project_.import_audio_clip(
                    column.id, scene, file, true,
                    reference_media_in_place_ ? engine::MediaStorage::reference
                                              : engine::MediaStorage::copy);
                project_.set_clip_stretch_mode(project_.clip_at(column.id, scene),
                    default_stretch_mode_);
            }
        }, gesture);
    } catch (const engine::MidiFileError& error) {
        return error.what();
    } catch (const engine::AudioFileError& error) {
        return error.what();
    } catch (const std::filesystem::filesystem_error& error) {
        return "\"" + engine::utf8(file.filename())
               + "\" could not be copied into the Project: " + error.code().message();
    } catch (const std::exception& error) {
        return error.what();
    }
    return refused;
}

GridModel::ReadFile GridModel::read_file(const std::filesystem::path& file)
{
    std::string ending = engine::utf8(file.extension());
    std::ranges::transform(ending, ending.begin(), [](unsigned char letter) {
        return static_cast<char>(std::tolower(letter));
    });
    ReadFile read;
    try {
        if (ending == ".mid" || ending == ".midi") {
            read.clips = project_.read_midi_clips(file, midi_files_);
        } else {
            read.clips.push_back(project_.read_audio_clip(
                file, true,
                reference_media_in_place_ ? engine::MediaStorage::reference
                                          : engine::MediaStorage::copy));
            read.clips.back().clip.audio()->stretch_mode = default_stretch_mode_;
        }
    } catch (const std::filesystem::filesystem_error& error) {
        read.message = "\"" + engine::utf8(file.filename())
                       + "\" could not be copied into the Project: " + error.code().message();
    } catch (const std::exception& error) {
        read.message = error.what();
    }
    return read;
}

CopiedClips GridModel::copied(std::size_t track, std::size_t scene) const
{
    CopiedClips copied{.grooves = project_.grooves()};
    if (!holds_clip(track, scene)) {
        return copied;
    }
    try {
        engine::TimelineClip clip = project_.as_on_timeline(project_.clip_at(track_id(track), scene));
        const bool midi = clip.clip.is_midi();
        copied.rows.push_back(
            {.midi = midi, .clips = {std::move(clip)}, .automation = {}, .track = track_id(track)});
    } catch (const std::invalid_argument&) {
        // Its file is missing, and with it how long it is.
    }
    return copied;
}

CopiedClips GridModel::copied_slots() const
{
    const std::vector<SlotPlace> slots = selected_slots();
    CopiedClips all{.grooves = project_.grooves()};
    std::size_t top = scene_count();
    for (const SlotPlace& slot : slots) {
        top = std::min(top, slot.scene);
    }
    // On the Timeline the Scenes follow one another, each as long as the longest clip in it.
    engine::Tick at = 0;
    for (std::size_t scene = top; scene < scene_count(); ++scene) {
        engine::Tick next = at;
        for (const SlotPlace& slot : slots) {
            if (slot.scene != scene) {
                continue;
            }
            CopiedClips one = copied(slot.track, scene);
            if (one.rows.empty()) {
                continue;
            }
            CopiedClips::Row& from = one.rows.front();
            from.clips.front().position = at;
            next = std::max(next, from.clips.front().end(project_.tempo_map()));
            auto row = std::ranges::find(all.rows, from.track, &CopiedClips::Row::track);
            if (row == all.rows.end()) {
                row = std::ranges::find_if(all.rows, [&](const CopiedClips::Row& other) {
                    return *track_position(other.track) > slot.track;
                });
                row = all.rows.insert(row, {.midi = from.midi, .track = from.track});
            }
            row->clips.push_back(std::move(from.clips.front()));
            row->below.push_back(scene - top);
        }
        at = next;
    }
    return all;
}

std::size_t GridModel::take_automation(const CopiedClips::Row& row,
                                       const engine::TimelineClip& clip, engine::ClipId put,
                                       engine::TrackId track)
{
    const engine::DestinationSurroundings around =
        around_ ? around_() : engine::DestinationSurroundings{};
    const engine::Tick end = clip.end(project_.tempo_map());
    std::size_t behind = 0;
    for (const CopiedClips::Row::Automation& one : row.automation) {
        if (one.from > clip.position || one.to < end) {
            continue; // of another clip
        }
        for (const engine::LanePart& part : one.parts) {
            const auto destination = row.track == track
                                         ? std::optional(part.destination)
                                         : engine::on_track(part.destination, track);
            if (!destination || project_.track_of(*destination) != track) {
                ++behind;
                continue;
            }
            project_.set_clip_automation(
                put, *destination,
                engine::for_clip(project_, around, {*destination, part.points},
                                 clip.position - one.from, clip));
        }
    }
    return behind;
}

std::string GridModel::put_clips(const CopiedClips& clips, std::size_t track, std::size_t scene)
{
    // Which track each row goes to; those left over have none.
    std::vector<engine::TrackId> onto;
    std::size_t next = track;
    for (const CopiedClips::Row& row : clips.rows) {
        const auto kind = row.midi ? engine::TrackKind::midi : engine::TrackKind::audio;
        while (next < track_count() && project_.tracks()[next].kind != kind) {
            ++next;
        }
        if (next >= track_count()) {
            break;
        }
        onto.push_back(track_id(next++));
    }
    for (std::size_t n = 0; n < onto.size(); ++n) {
        for (std::size_t each = 0; each < clips.rows[n].clips.size(); ++each) {
            if (std::string why = why_not_there(*track_position(onto[n]), scene + clips.rows[n].scene_of(each));
                !why.empty()) {
                return why;
            }
        }
    }
    std::size_t placed = 0;
    std::size_t behind = 0;
    std::vector<SlotPlace> pasted;
    if (!onto.empty()) {
        std::string refused = editor_.edit("Paste Clip", [&] {
            for (std::size_t n = 0; n < onto.size(); ++n) {
                for (std::size_t each = 0; each < clips.rows[n].clips.size(); ++each) {
                    const engine::TimelineClip& clip = clips.rows[n].clips[each];
                    const std::size_t at = scene + clips.rows[n].scene_of(each);
                    while (project_.scene_count() <= at) {
                        (void)project_.add_scene();
                    }
                    const engine::ClipId put = project_.put_in_slot(onto[n], at, clip);
                    pasted.push_back({*track_position(onto[n]), at});
                    bring_groove(project_, put, clips.grooves);
                    behind += automation_in(clip) - project_.clip_automation(put).size();
                    behind += take_automation(clips.rows[n], clip, put, onto[n]);
                    ++placed;
                }
            }
        });
        if (!refused.empty()) {
            return refused;
        }
        if (!pasted.empty()) {
            select_slots(pasted, pasted.front());
        }
    }
    if (editor_.holds_back()) {
        return {};
    }
    const std::string out = left_out(clips.count() - placed);
    return out.empty() ? left_behind(behind) : out;
}

std::string GridModel::paste_clips(const CopiedClips& clips)
{
    const Selection at = selection();
    if (at.kind != Selection::Kind::clip && at.kind != Selection::Kind::empty_slot) {
        return "Select the Slot to paste into first.";
    }
    return put_clips(clips, at.track, at.scene);
}

std::string GridModel::collect_media(std::size_t* collected)
{
    if (collected != nullptr) {
        *collected = 0;
    }
    std::size_t count = 0;
    try {
        if (std::string refused = editor_.edit(
                "Collect Media", [&] { count = project_.collect_media(); });
            !refused.empty()) {
            return refused;
        }
    } catch (const std::filesystem::filesystem_error& error) {
        return std::string("The files could not be collected into the Project: ")
               + error.code().message();
    } catch (const std::exception& error) {
        return error.what();
    }
    if (collected != nullptr) {
        *collected = count;
    }
    return {};
}

std::string GridModel::relink_media(const std::vector<MediaLink>& links, std::size_t* relinked)
{
    if (relinked != nullptr) {
        *relinked = 0;
    }
    std::string messages;
    std::size_t count = 0;
    const auto refuse = [&messages](const std::filesystem::path& file, const std::string& why) {
        if (!messages.empty()) {
            messages += '\n';
        }
        messages += "Could not link \"" + engine::utf8(file.filename()) + "\": " + why;
    };
    // One step for the files that can be linked; the others are only reported.
    std::string refused = editor_.edit("Relink Media", [&] {
        for (const MediaLink& link : links) {
            try {
                count += project_.relink_media(link.missing, link.file,
                                               reference_media_in_place_
                                                   ? engine::MediaStorage::reference
                                                   : engine::MediaStorage::copy);
            } catch (const engine::AudioFileError& error) {
                refuse(link.missing, error.what());
            } catch (const std::filesystem::filesystem_error& error) {
                refuse(link.missing, error.code().message());
            } catch (const std::exception& error) {
                refuse(link.missing, error.what());
            }
        }
    });
    if (relinked != nullptr) {
        *relinked = count;
    }
    return refused.empty() ? messages : refused;
}

std::string GridModel::create_midi_clip(std::size_t track, std::size_t scene)
{
    if (std::string why = why_not_there(track, scene); !why.empty()) {
        return why;
    }
    try {
        return editor_.edit("Create MIDI Clip",
                     [&] { (void)project_.create_midi_clip(track_id(track), scene); });
    } catch (const engine::IncompatibleSlot&) {
        return "A MIDI clip can only go on a MIDI Track.";
    }
}

void GridModel::remove_clip(std::size_t track, std::size_t scene)
{
    editor_.edit("Delete Clip", [&] { project_.remove_clip(track_id(track), scene); });
}

engine::TrackId GridModel::track_id(std::size_t track) const
{
    return project_.tracks().at(track).id;
}

engine::SceneId GridModel::scene_id(std::size_t scene) const
{
    return project_.scenes().at(scene).id;
}

std::vector<engine::TrackId> GridModel::track_ids() const
{
    return ids_of(project_.tracks());
}

std::vector<engine::SceneId> GridModel::scene_ids() const
{
    return ids_of(project_.scenes());
}

std::optional<std::size_t> GridModel::track_position(engine::TrackId track) const
{
    return position_of(project_.tracks(), track);
}

std::optional<std::size_t> GridModel::scene_position(engine::SceneId scene) const
{
    return position_of(project_.scenes(), scene);
}

std::optional<engine::Colour> GridModel::track_colour(std::size_t track) const
{
    return project_.tracks().at(track).colour;
}

std::optional<engine::Colour> GridModel::scene_colour(std::size_t scene) const
{
    return project_.scenes().at(scene).colour;
}

std::string GridModel::unused_track_name(const std::string& prefix) const
{
    for (std::size_t number = 1;; ++number) {
        std::string name = prefix + " " + std::to_string(number);
        const auto& tracks = project_.tracks();
        if (std::ranges::none_of(tracks, [&](const engine::Track& t) { return t.name == name; })) {
            return name;
        }
    }
}

std::size_t GridModel::add_audio_track(const std::string& name)
{
    engine::TrackId added{};
    editor_.edit("Add Audio Track", [&] {
        added = project_.add_audio_track(name.empty() ? unused_track_name("Audio") : name);
    });
    return track_position(added).value_or(0);
}

std::size_t GridModel::add_midi_track(const std::string& name)
{
    engine::TrackId added{};
    editor_.edit("Add MIDI Track", [&] {
        added = project_.add_midi_track(name.empty() ? unused_track_name("MIDI") : name);
    });
    return track_position(added).value_or(0);
}

std::size_t GridModel::add_group(const std::string& name)
{
    engine::TrackId added{};
    editor_.edit("Add Group", [&] {
        added = project_.add_group(name.empty() ? unused_track_name("Group") : name);
    });
    return track_position(added).value_or(0);
}

std::size_t GridModel::add_return(const std::string& name)
{
    engine::TrackId added{};
    editor_.edit("Add Return", [&] {
        added = project_.add_return(name.empty() ? unused_track_name("Return") : name);
    });
    return track_position(added).value_or(0);
}

std::string GridModel::remove_track(std::size_t track)
{
    return remove_tracks({track_id(track)});
}

std::string GridModel::why_tracks_stay(const std::vector<engine::TrackId>& tracks) const
{
    const std::size_t outermost = project_.outermost(tracks).size();
    for (const engine::Track& track : project_.tracks()) {
        if (!engine_.recorder().records_sound(track.id)
            && (slots_ == nullptr || !slots_->in_track(track.id))) {
            continue;
        }
        std::vector<engine::TrackId> with = tracks;
        with.push_back(track.id);
        if (project_.outermost(with).size() == outermost) { // it is one, or in a Group that is
            return track.name + " is being recorded: it cannot be deleted.";
        }
    }
    return {};
}

std::string GridModel::remove_tracks(const std::vector<engine::TrackId>& tracks)
{
    if (std::string why = why_tracks_stay(tracks); !why.empty()) {
        return why;
    }
    const std::vector<engine::TrackId> outermost = project_.outermost(tracks);
    return editor_.edit(tracks.size() > 1 ? "Delete Tracks" : "Delete Track", [&] {
        for (const engine::TrackId track : outermost) {
            project_.remove_track(track);
        }
    });
}

std::vector<engine::TrackId> GridModel::duplicate_tracks(const std::vector<engine::TrackId>& tracks)
{
    const std::vector<engine::TrackId> outermost = project_.outermost(tracks);
    std::vector<engine::TrackId> copies;
    editor_.edit(tracks.size() > 1 ? "Duplicate Tracks" : "Duplicate Track", [&] {
        for (const engine::TrackId track : outermost) {
            copies.push_back(copy_track(track));
        }
    });
    return copies;
}

engine::TrackId GridModel::copy_track(engine::TrackId track)
{
    const engine::TrackId copy = project_.duplicate_track(track);
    start_track_plugins(project_, track, copy, states_now(engine_.plugins()));
    return copy;
}

void GridModel::start_track_plugins(const engine::Project& from, engine::TrackId original,
                                    engine::TrackId copy, const PluginStateOf& state_of)
{
    const auto position_in = [](const engine::Project& project, engine::TrackId track) {
        return static_cast<std::size_t>(
            std::ranges::find(project.tracks(), track, &engine::Track::id)
            - project.tracks().begin());
    };
    const std::size_t first = position_in(from, original);
    const std::size_t first_copy = position_in(project_, copy);
    for (std::size_t n = 0; first + n < from.track_end(first); ++n) {
        start_copies(engine_.plugins(), from.tracks()[first + n].devices,
                     project_.tracks()[first_copy + n].devices, state_of);
    }
}

void GridModel::paste_tracks(const engine::Project& from,
                             const std::vector<engine::TrackId>& tracks,
                             const PluginStateOf& state_of)
{
    if (editor_.holds_back()) {
        return;
    }
    std::optional<engine::TrackId> after;
    if (const std::vector<engine::TrackId> selected = selected_track_ids(); !selected.empty()) {
        after = selected.back();
    } else if (const Selection at = selection();
               at.kind == Selection::Kind::clip || at.kind == Selection::Kind::empty_slot) {
        after = track_id(at.track);
    }
    std::vector<engine::TrackId> copies;
    editor_.edit(tracks.size() > 1 ? "Paste Tracks" : "Paste Track", [&] {
        copies = project_.paste_tracks(from, tracks, after);
        for (std::size_t n = 0; n < copies.size(); ++n) {
            start_track_plugins(from, tracks[n], copies[n], state_of);
        }
    });
    select_track_ids(copies);
}

std::size_t GridModel::duplicate_track(std::size_t track)
{
    engine::TrackId copy{};
    editor_.edit("Duplicate Track", [&] { copy = copy_track(track_id(track)); });
    return track_position(copy).value_or(track);
}

void GridModel::rename_track(std::size_t track, const std::string& name)
{
    editor_.edit("Rename Track", [&] { project_.rename_track(track_id(track), name); });
}

void GridModel::set_track_colour(std::size_t track, std::optional<engine::Colour> colour)
{
    editor_.edit("Change Track Colour",
                 [&] { project_.set_track_colour(track_id(track), colour); });
}

void GridModel::move_track(std::size_t track, std::size_t to)
{
    editor_.edit("Move Track", [&] { project_.move_track(track_id(track), to); });
}

std::size_t GridModel::move_track_left(std::size_t track)
{
    if (!can_move_left(track)) {
        return track;
    }
    const engine::TrackId id = track_id(track);
    move_track(track, track - 1);
    return track_position(id).value_or(track);
}

std::size_t GridModel::move_track_right(std::size_t track)
{
    if (!can_move_right(track)) {
        return track;
    }
    const engine::TrackId id = track_id(track);
    move_track(track, project_.track_end(track));
    return track_position(id).value_or(track);
}

std::vector<engine::TrackId> GridModel::dragged_with(std::size_t track) const
{
    return is_track_selected(track) ? selected_track_ids() : std::vector{track_id(track)};
}

std::optional<GridModel::TrackDrop>
GridModel::track_drop(std::size_t dragged, std::optional<grid_layout::ColumnPoint> point) const
{
    using Part = grid_layout::ColumnPart;
    const auto& tracks = project_.tracks();
    const std::vector<engine::TrackId> moved = dragged_with(dragged);
    const bool with_return = std::ranges::any_of(moved, [this](engine::TrackId track) {
        return is_return(track_position(track).value());
    });
    const std::size_t end = with_return ? tracks.size() : project_.first_return();
    if (!point || point->column >= end) {
        return TrackDrop{std::nullopt, std::nullopt, end};
    }
    const auto [column, part] = *point;
    if (with_return && !is_return(column)) {
        return std::nullopt;
    }
    if (column == dragged && part == Part::middle) {
        return std::nullopt;
    }
    const engine::Track& under = tracks[column];
    const bool into = is_group(column)
                      && (part == Part::middle || (part == Part::right_edge && !is_folded(column)));

    TrackDrop drop;
    if (into && part == Part::middle) {
        drop = {under.id, std::nullopt, project_.track_end(column)};
    } else if (part == Part::left_edge || (part == Part::middle && column < dragged)) {
        drop = {under.group, under.id, column};
    } else {
        // After it: before the next in that Group, if there is one.
        drop = {into ? under.id : under.group, std::nullopt,
                into ? column + 1 : project_.track_end(column)};
        if (drop.position < end && tracks[drop.position].group == drop.group) {
            drop.before = tracks[drop.position].id;
        }
    }
    for (auto around = drop.group; around; around = project_.track(*around).group) {
        if (std::ranges::find(moved, *around) != moved.end()) {
            return std::nullopt;
        }
    }
    return drop;
}

void GridModel::drop_track(std::size_t dragged, std::optional<grid_layout::ColumnPoint> point)
{
    if (const auto drop = track_drop(dragged, point)) {
        const std::vector<engine::TrackId> moved = dragged_with(dragged);
        editor_.edit(moved.size() > 1 ? "Move Tracks" : "Move Track",
                     [&] { project_.place_tracks(moved, drop->group, drop->before); });
        select_shown();
    }
}

bool GridModel::can_move_left(std::size_t track) const
{
    // The first in a Group comes straight after it, and the first Return after
    // the tracks.
    const auto& tracks = project_.tracks();
    return track > 0 && tracks.at(track).group != tracks.at(track - 1).id
           && is_return(track) == is_return(track - 1);
}

bool GridModel::can_move_right(std::size_t track) const
{
    const auto& tracks = project_.tracks();
    const std::size_t next = project_.track_end(track);
    return next < tracks.size() && tracks[next].group == tracks[track].group
           && is_return(next) == is_return(track);
}

std::size_t GridModel::add_scene(const std::string& name)
{
    editor_.edit("Add Scene", [&] { (void)project_.add_scene(name); });
    return std::max<std::size_t>(project_.scene_count(), 1) - 1;
}

void GridModel::remove_scene(std::size_t scene)
{
    if (slots_ != nullptr && slots_->in_scene(scene)) {
        remark_ = scene_label(scene) + " is being recorded into: it cannot be deleted.";
        return;
    }
    editor_.edit("Delete Scene", [&] { project_.remove_scene(scene); });
}

bool GridModel::any_clip_plays() const
{
    return std::ranges::any_of(project_.tracks(), [this](const engine::Track& track) {
        const engine::TrackPlayback playback = engine_.playback(track.id);
        return playback.clip && playback.with_grid;
    });
}

std::optional<std::size_t> GridModel::capture_playing_clips()
{
    // As it is now: what plays may change while the Project is edited.
    std::vector<engine::ClipPlace> playing;
    // The new Scene is to leave these as they are (GRID-70).
    std::vector<engine::TrackId> with_timeline;
    for (const engine::Track& track : project_.tracks()) {
        const engine::TrackPlayback playback = engine_.playback(track.id);
        if (!playback.with_grid && !track.timeline.empty()) {
            with_timeline.push_back(track.id);
            continue;
        }
        const auto place = playback.clip ? project_.find_clip(*playback.clip) : std::nullopt;
        if (place && place->timeline == nullptr && place->track == track.id) {
            playing.push_back(*place);
        }
    }
    if (playing.empty() || editor_.holds_back()) {
        return std::nullopt;
    }
    const Selection selected = selection();
    const bool below = selected.kind == Selection::Kind::scene
                       || selected.kind == Selection::Kind::clip
                       || selected.kind == Selection::Kind::empty_slot;
    const std::size_t added = below ? selected.scene + 1 : project_.scene_count();
    editor_.edit("Capture Playing Clips", [&] {
        (void)project_.add_scene({}, added);
        for (const engine::ClipPlace& one : playing) {
            const std::size_t from = one.scene + (one.scene >= added ? 1 : 0);
            if (one.midi != nullptr) {
                (void)project_.copy_midi_clip(one.track, from, one.track, added);
            } else {
                (void)project_.copy_clip(one.track, from, one.track, added);
            }
        }
        for (const engine::TrackId track : with_timeline) {
            project_.set_stop_mark(track, added, false);
        }
    });
    return added;
}

std::size_t GridModel::duplicate_scene(std::size_t scene)
{
    engine::SceneId copy{};
    editor_.edit("Duplicate Scene", [&] { copy = project_.duplicate_scene(scene); });
    return scene_position(copy).value_or(scene);
}

void GridModel::rename_scene(std::size_t scene, const std::string& name)
{
    editor_.edit("Rename Scene", [&] { project_.rename_scene(scene, name); });
}

void GridModel::set_scene_colour(std::size_t scene, std::optional<engine::Colour> colour)
{
    editor_.edit("Change Scene Colour", [&] { project_.set_scene_colour(scene, colour); });
}

std::optional<engine::ClipId> GridModel::clip_in(std::size_t track, std::size_t scene) const
{
    const engine::Slot& slot = project_.tracks().at(track).slots.at(scene);
    return slot.empty() ? std::nullopt : std::optional(slot.clip->id);
}

std::optional<std::size_t> GridModel::scene_of(std::size_t track, engine::ClipId clip) const
{
    const auto& slots = project_.tracks().at(track).slots;
    const auto at = std::ranges::find_if(slots, [clip](const engine::Slot& slot) {
        return !slot.empty() && slot.clip->id == clip;
    });
    return at != slots.end() ? std::optional(static_cast<std::size_t>(at - slots.begin()))
                             : std::nullopt;
}

std::string GridModel::scene_name(std::size_t scene) const
{
    return project_.scenes().at(scene).name;
}

void GridModel::move_scene(std::size_t scene, std::size_t to)
{
    if (slots_ != nullptr && slots_->in_scene(scene)) {
        remark_ = scene_label(scene) + " is being recorded into: it cannot be moved.";
        return;
    }
    editor_.edit("Move Scene", [&] { project_.move_scene(scene, to); });
}

void GridModel::rename_clip(std::size_t track, std::size_t scene, const std::string& name)
{
    editor_.edit("Rename Clip", [&] {
        project_.set_clip_name(project_.clip_at(track_id(track), scene), name);
    });
}

void GridModel::set_clip_colour(std::size_t track, std::size_t scene,
                                std::optional<engine::Colour> colour)
{
    editor_.edit("Change Clip Colour", [&] {
        project_.set_clip_colour(project_.clip_at(track_id(track), scene), colour);
    });
}

std::optional<std::size_t> GridModel::duplicate_clip(std::size_t track, std::size_t scene)
{
    const auto& slots = project_.tracks().at(track).slots;
    std::size_t below = scene + 1;
    while (below < slots.size() && !slots[below].empty()) {
        ++below;
    }
    if (below < slots.size()) {
        if (remark_ = why_not_there(track, below); !remark_.empty()) {
            return std::nullopt;
        }
    }
    std::optional<std::size_t> copy;
    editor_.edit("Duplicate Clip",
                 [&] { copy = project_.duplicate_clip(track_id(track), scene); });
    return copy;
}

namespace {

// Why a clip cannot go on a track of this kind.
std::string wrong_track(engine::TrackKind kind)
{
    switch (kind) {
    case engine::TrackKind::audio:
        return "A MIDI clip cannot go on an Audio Track.";
    case engine::TrackKind::midi:
        return "An audio clip cannot go on a MIDI Track.";
    case engine::TrackKind::group:
        return "A clip cannot go on a Group.";
    case engine::TrackKind::return_track:
        return "A clip cannot go on a Return.";
    }
    return {};
}

// How many envelopes the clip in the Slot has.
std::size_t automation_at(const engine::Project& project, std::size_t track, std::size_t scene)
{
    const engine::Slot& slot = project.tracks().at(track).slots.at(scene);
    return slot.empty() ? 0 : slot.clip->automation.size();
}

} // namespace

std::string GridModel::move_clip(std::size_t from_track, std::size_t from_scene,
                                 std::size_t to_track, std::size_t to_scene)
{
    return carry_each({{{from_track, from_scene}, {to_track, to_scene}}}, false);
}

std::string GridModel::copy_clip(std::size_t from_track, std::size_t from_scene,
                                 std::size_t to_track, std::size_t to_scene)
{
    return carry_each({{{from_track, from_scene}, {to_track, to_scene}}}, true);
}

std::string GridModel::carry_each(const std::vector<std::pair<SlotPlace, SlotPlace>>& ways,
                                  bool copy)
{
    for (const auto& [from, to] : ways) {
        if (std::string why = why_not_there(to.track, to.scene); !why.empty()) {
            return why;
        }
        const engine::TrackKind kind = project_.tracks().at(to.track).kind;
        const bool midi = project_.tracks().at(from.track).slots.at(from.scene).clip.is_midi();
        if (kind != (midi ? engine::TrackKind::midi : engine::TrackKind::audio)) {
            return wrong_track(kind);
        }
    }
    std::size_t behind = 0;
    std::string refused = editor_.edit(
        std::string(copy ? "Copy Clip" : "Move Clip") + (ways.size() > 1 ? "s" : ""), [&] {
            for (const auto& [from, to] : ways) {
                const std::size_t had = automation_at(project_, from.track, from.scene);
                if (!copy) {
                    project_.move_clip(track_id(from.track), from.scene, track_id(to.track),
                                       to.scene);
                } else if (is_midi_track(from.track)) {
                    (void)project_.copy_midi_clip(track_id(from.track), from.scene,
                                                  track_id(to.track), to.scene);
                } else {
                    (void)project_.copy_clip(track_id(from.track), from.scene,
                                             track_id(to.track), to.scene);
                }
                behind += had - automation_at(project_, to.track, to.scene);
            }
        });
    if (refused.empty()) {
        remark_ = left_behind(behind);
    }
    return refused;
}

std::string GridModel::carry_slots(SlotPlace from, SlotPlace to, bool copy)
{
    std::vector<SlotPlace> slots = selected_slots();
    if (std::ranges::find(slots, from) == slots.end()) {
        slots = {from};
    }
    const std::vector<std::size_t> shown = shown_tracks();
    const auto column = [&shown](std::size_t track) {
        return std::ranges::find(shown, track) - shown.begin();
    };
    const auto right = column(to.track) - column(from.track);
    const auto down = static_cast<std::ptrdiff_t>(to.scene) - static_cast<std::ptrdiff_t>(from.scene);
    if (right == 0 && down == 0) {
        return {};
    }
    std::vector<std::pair<SlotPlace, SlotPlace>> ways;
    std::vector<SlotPlace> there;
    for (const SlotPlace& slot : slots) {
        const auto at = column(slot.track) + right;
        const auto scene = static_cast<std::ptrdiff_t>(slot.scene) + down;
        if (at < 0 || at >= std::ssize(shown) || scene < 0 || scene >= static_cast<std::ptrdiff_t>(scene_count())) {
            return "There is no Slot there for each of the clips.";
        }
        there.push_back({shown[static_cast<std::size_t>(at)], static_cast<std::size_t>(scene)});
        ways.emplace_back(slot, there.back());
    }
    if (right > 0 || (right == 0 && down > 0)) {
        std::ranges::reverse(ways); // so that none goes where one of them still is
    }
    if (std::string refused = carry_each(ways, copy); !refused.empty()) {
        return refused;
    }
    if (!editor_.holds_back()) {
        select_slots(there, to);
    }
    return {};
}

void GridModel::select_track(std::size_t track)
{
    select_track_ids({track_id(track)});
}

void GridModel::select_track_ids(std::vector<engine::TrackId> tracks)
{
    selected_tracks_ = std::move(tracks);
    if (selected_tracks_.empty()) {
        select(Target::none);
        return;
    }
    selected_track_ = selected_tracks_.back();
    select(Target::track);
}

void GridModel::toggle_track(std::size_t track)
{
    std::vector<engine::TrackId> tracks = selected_track_ids();
    if (std::erase(tracks, track_id(track)) == 0) {
        tracks.push_back(track_id(track));
    }
    select_track_ids(std::move(tracks));
}

void GridModel::select_tracks_to(std::size_t track)
{
    const Selection from = selection();
    if (from.kind != Selection::Kind::track) {
        select_track(track);
        return;
    }
    std::vector<engine::TrackId> tracks;
    for (const std::size_t n : shown_tracks()) {
        if (n >= std::min(from.track, track) && n <= std::max(from.track, track)
            && n != from.track) {
            tracks.push_back(track_id(n));
        }
    }
    tracks.push_back(track_id(from.track));
    select_track_ids(std::move(tracks));
}

void GridModel::pick_track(std::size_t track)
{
    if (!is_track_selected(track)) {
        select_track(track);
        return;
    }
    std::vector<engine::TrackId> tracks = selected_track_ids();
    std::erase(tracks, track_id(track));
    tracks.push_back(track_id(track));
    select_track_ids(std::move(tracks));
}

std::vector<std::size_t> GridModel::selected_tracks() const
{
    std::vector<std::size_t> positions;
    if (target_ != Target::track || !track_position(selected_track_)) {
        return positions;
    }
    for (const engine::TrackId track : selected_tracks_) {
        if (const auto position = track_position(track)) {
            positions.push_back(*position);
        }
    }
    std::ranges::sort(positions);
    return positions;
}

std::vector<engine::TrackId> GridModel::selected_track_ids() const
{
    std::vector<engine::TrackId> tracks;
    if (!selected_tracks().empty()) {
        std::ranges::copy_if(selected_tracks_, std::back_inserter(tracks),
                             [this](engine::TrackId track) {
                                 return track_position(track).has_value();
                             });
    }
    return tracks;
}

bool GridModel::is_track_selected(std::size_t track) const
{
    return std::ranges::binary_search(selected_tracks(), track);
}

bool GridModel::can_group() const
{
    const std::vector<std::size_t> tracks = selected_tracks();
    return !tracks.empty() && !is_return(tracks.back());
}

bool GridModel::group_selection()
{
    if (!can_group() || editor_.holds_back()) {
        return false;
    }
    const std::vector<engine::TrackId> tracks = selected_track_ids();
    engine::TrackId group{};
    editor_.edit(tracks.size() > 1 ? "Group Tracks" : "Group Track",
                 [&] { group = project_.group_tracks(tracks, unused_track_name("Group")); });
    select_track_ids({group});
    return true;
}

bool GridModel::can_ungroup() const
{
    return std::ranges::any_of(selected_tracks(),
                               [this](std::size_t track) { return is_group(track); });
}

bool GridModel::ungroup_selection()
{
    if (!can_ungroup() || editor_.holds_back()) {
        return false;
    }
    std::vector<engine::TrackId> groups = selected_track_ids();
    std::erase_if(groups, [this](engine::TrackId track) {
        return project_.track(track).kind != engine::TrackKind::group;
    });
    const auto removed = [&groups](engine::TrackId track) {
        return std::ranges::find(groups, track) != groups.end();
    };
    std::vector<engine::TrackId> freed;
    for (const engine::Track& track : project_.tracks()) {
        if (track.group && removed(*track.group) && !removed(track.id)) {
            freed.push_back(track.id);
        }
    }
    editor_.edit("Ungroup", [&] {
        for (const engine::TrackId group : groups) {
            project_.ungroup(group);
        }
    });
    std::ranges::reverse(freed); // the first of them is the one shown
    select_track_ids(std::move(freed));
    return true;
}

void GridModel::select_scene(std::size_t scene)
{
    selected_scene_ = scene_id(scene);
    select(Target::scene);
}

void GridModel::select_next_scene(bool back)
{
    if (scene_count() == 0) {
        return;
    }
    const std::size_t last = scene_count() - 1;
    const Selection now = selection();
    using Kind = Selection::Kind;
    if (now.kind != Kind::scene && now.kind != Kind::clip && now.kind != Kind::empty_slot) {
        select_scene(back ? last : 0);
    } else if (back) {
        select_scene(now.scene > 0 ? now.scene - 1 : 0);
    } else {
        select_scene(std::min(now.scene + 1, last));
    }
}

void GridModel::select_slot(std::size_t track, std::size_t scene)
{
    selected_track_ = track_id(track);
    selected_scene_ = scene_id(scene);
    select(Target::slot);
}

void GridModel::select_slots(const std::vector<SlotPlace>& slots, SlotPlace shown)
{
    select_slot(shown.track, shown.scene); // which lets go of the others
    for (const SlotPlace& slot : slots) {
        if (slot != shown) {
            more_slots_.emplace_back(track_id(slot.track), scene_id(slot.scene));
        }
    }
}

void GridModel::toggle_slot(std::size_t track, std::size_t scene)
{
    std::vector<SlotPlace> slots = selected_slots();
    const SlotPlace one{track, scene};
    if (std::erase(slots, one) == 0) {
        select_slots(slots, one);
    } else if (slots.empty()) {
        select(Target::none);
    } else {
        const Selection now = selection();
        const SlotPlace shown{now.track, now.scene};
        select_slots(slots, shown == one ? slots.back() : shown);
    }
}

void GridModel::select_slots_to(std::size_t track, std::size_t scene)
{
    const Selection from = selection();
    if (from.kind != Selection::Kind::clip && from.kind != Selection::Kind::empty_slot) {
        select_slot(track, scene);
        return;
    }
    std::vector<SlotPlace> slots;
    for (const std::size_t n : shown_tracks()) {
        if (n < std::min(from.track, track) || n > std::max(from.track, track)) {
            continue;
        }
        for (std::size_t at = std::min(from.scene, scene); at <= std::max(from.scene, scene); ++at) {
            if (holds_clip(n, at)) {
                slots.push_back({n, at});
            }
        }
    }
    select_slots(slots, {from.track, from.scene});
    slots_end_ = {track_id(track), scene_id(scene)};
}

GridModel::SlotPlace GridModel::slots_end() const
{
    const Selection now = selection();
    const auto track = slots_end_ ? track_position(slots_end_->first) : std::nullopt;
    const auto scene = slots_end_ ? scene_position(slots_end_->second) : std::nullopt;
    return track && scene ? SlotPlace{*track, *scene} : SlotPlace{now.track, now.scene};
}

void GridModel::pick_slot(std::size_t track, std::size_t scene)
{
    select_slots(is_slot_selected(track, scene) ? selected_slots() : std::vector<SlotPlace>{},
                 {track, scene});
}

bool GridModel::select_all_clips()
{
    std::vector<SlotPlace> slots;
    for (const std::size_t track : shown_tracks()) {
        for (std::size_t scene = 0; scene < scene_count(); ++scene) {
            if (holds_clip(track, scene)) {
                slots.push_back({track, scene});
            }
        }
    }
    if (slots.empty()) {
        return false;
    }
    const Selection now = selection();
    const SlotPlace shown{now.track, now.scene};
    select_slots(slots, now.kind == Selection::Kind::clip ? shown : slots.front());
    return true;
}

std::vector<GridModel::SlotPlace> GridModel::selected_slots() const
{
    std::vector<SlotPlace> slots;
    if (target_ != Target::slot) {
        return slots;
    }
    const auto add = [&](engine::TrackId track, engine::SceneId scene) {
        const auto at = track_position(track);
        const auto row = scene_position(scene);
        if (at && row && holds_clip(*at, *row)) {
            slots.push_back({*at, *row});
        }
    };
    add(selected_track_, selected_scene_);
    for (const auto& [track, scene] : more_slots_) {
        add(track, scene);
    }
    std::ranges::sort(slots);
    return slots;
}

bool GridModel::is_slot_selected(std::size_t track, std::size_t scene) const
{
    const Selection now = selection();
    return ((now.kind == Selection::Kind::clip || now.kind == Selection::Kind::empty_slot)
            && now.track == track && now.scene == scene)
           || std::ranges::binary_search(selected_slots(), SlotPlace{track, scene});
}

std::vector<engine::ClipId> GridModel::selected_clip_ids() const
{
    std::vector<engine::ClipId> clips;
    for (const SlotPlace& slot : selected_slots()) {
        clips.push_back(*clip_in(slot.track, slot.scene));
    }
    if (target_ == Target::track) {
        std::ranges::copy_if(timeline_clips_, std::back_inserter(clips), [this](engine::ClipId id) {
            const auto there = project_.find_clip(id);
            return there && there->timeline != nullptr;
        });
    }
    return clips;
}

void GridModel::set_selected_colour(std::optional<engine::Colour> colour)
{
    if (const std::vector<engine::TrackId> tracks = selected_track_ids(); !tracks.empty()) {
        editor_.edit(tracks.size() > 1 ? "Change Track Colours" : "Change Track Colour", [&] {
            for (const engine::TrackId track : tracks) {
                project_.set_track_colour(track, colour);
            }
        });
        return;
    }
    const std::vector<engine::ClipId> clips = selected_clip_ids();
    editor_.edit(clips.size() > 1 ? "Change Clip Colours" : "Change Clip Colour", [&] {
        for (const engine::ClipId clip : clips) {
            project_.set_clip_colour(clip, colour);
        }
    });
}

void GridModel::set_selected_launch_mode(engine::LaunchMode mode)
{
    editor_.edit("Change Launch Mode", [&] {
        for (const engine::ClipId clip : selected_clip_ids()) {
            project_.set_clip_launch_mode(clip, mode);
        }
    });
}

void GridModel::set_selected_launch_quantization(
    std::optional<engine::LaunchQuantization> quantization)
{
    editor_.edit("Change Clip Launch Quantization", [&] {
        for (const engine::ClipId clip : selected_clip_ids()) {
            project_.set_clip_launch_quantization(clip, quantization);
        }
    });
}

void GridModel::select_main() noexcept
{
    select(Target::main);
}

void GridModel::clear_selection() noexcept
{
    select(Target::none);
}

void GridModel::select(Target target) noexcept
{
    target_ = target;
    timeline_clips_.clear();
    more_slots_.clear();
    slots_end_.reset();
    ++selections_;
    engine_.set_selected_track(target == Target::track || target == Target::slot
                                   ? std::optional(selected_track_)
                                   : std::nullopt);
}

GridModel::Selection GridModel::selection() const
{
    const auto track = track_position(selected_track_);
    const auto scene = scene_position(selected_scene_);
    switch (target_) {
    case Target::track:
        if (track) {
            return {Selection::Kind::track, *track, 0};
        }
        break;
    case Target::scene:
        if (scene) {
            return {Selection::Kind::scene, 0, *scene};
        }
        break;
    case Target::slot:
        if (track && scene) {
            return {holds_clip(*track, *scene)
                        ? Selection::Kind::clip
                        : Selection::Kind::empty_slot,
                    *track, *scene};
        }
        break;
    case Target::main:
        return {Selection::Kind::main, 0, 0};
    case Target::none:
        break;
    }
    return {};
}

bool GridModel::delete_selection()
{
    const Selection selected = selection();
    switch (selected.kind) {
    case Selection::Kind::track:
        if (!remove_tracks(selected_track_ids()).empty()) {
            return false;
        }
        break;
    case Selection::Kind::scene:
        remove_scene(selected.scene);
        break;
    case Selection::Kind::clip:
    case Selection::Kind::empty_slot: // several can be selected from an empty one
        if (const std::vector<SlotPlace> slots = selected_slots(); !slots.empty()) {
            editor_.edit(slots.size() > 1 ? "Delete Clips" : "Delete Clip", [&] {
                for (const SlotPlace& slot : slots) {
                    project_.remove_clip(track_id(slot.track), slot.scene);
                }
            });
            return true; // the Slot stays selected
        }
        return false;
    case Selection::Kind::main:
    case Selection::Kind::none:
        return false;
    }
    select(Target::none);
    return true;
}

bool GridModel::duplicate_selection()
{
    const Selection selected = selection();
    switch (selected.kind) {
    case Selection::Kind::track:
        select_track_ids(duplicate_tracks(selected_track_ids()));
        return true;
    case Selection::Kind::scene:
        select_scene(duplicate_scene(selected.scene));
        return true;
    case Selection::Kind::clip:
    case Selection::Kind::empty_slot:
        return duplicate_slots(selected_slots());
    case Selection::Kind::main:
    case Selection::Kind::none:
        return false;
    }
    return false;
}

bool GridModel::duplicate_slots(const std::vector<SlotPlace>& slots)
{
    // Those of a track keep their order, below what is there.
    std::vector<std::pair<SlotPlace, SlotPlace>> ways;
    std::vector<SlotPlace> copies;
    for (const SlotPlace& slot : slots) {
        const auto& all = project_.tracks().at(slot.track).slots;
        for (std::size_t below = slot.scene + 1; below < all.size(); ++below) {
            const SlotPlace to{slot.track, below};
            if (all[below].empty() && why_not_there(slot.track, below).empty()
                && std::ranges::find(copies, to) == copies.end()) {
                ways.emplace_back(slot, to);
                copies.push_back(to);
                break;
            }
        }
    }
    if (ways.empty() || ways.size() < slots.size()) {
        return false;
    }
    editor_.edit(ways.size() > 1 ? "Duplicate Clips" : "Duplicate Clip", [&] {
        for (const auto& [from, to] : ways) {
            if (is_midi_track(from.track)) {
                (void)project_.copy_midi_clip(track_id(from.track), from.scene, track_id(to.track),
                                              to.scene);
            } else {
                (void)project_.copy_clip(track_id(from.track), from.scene, track_id(to.track),
                                         to.scene);
            }
        }
    });
    if (!editor_.holds_back()) {
        select_slots(copies, copies.front());
    }
    return true;
}

bool GridModel::launch_selection()
{
    if (!can_launch_selection()) {
        return false;
    }
    const Selection selected = selection();
    if (selected.kind == Selection::Kind::scene) {
        launch_scene(selected.scene);
    } else {
        launch(selected.track, selected.scene);
    }
    return true;
}

bool GridModel::press_launch_selection()
{
    const Selection selected = selection();
    if (selected.kind != Selection::Kind::clip) {
        return launch_selection();
    }
    press_launch(selected.track, selected.scene);
    return true;
}

bool GridModel::can_nudge() const
{
    const Selection selected = selection();
    if (selected.kind != Selection::Kind::track && selected.kind != Selection::Kind::clip
        && selected.kind != Selection::Kind::empty_slot) {
        return false;
    }
    for (std::size_t track = 0; track < project_.tracks().size(); ++track) {
        const auto around = groups_over(track);
        if ((track == selected.track || std::ranges::find(around, selected.track) != around.end())
            && engine_.playback(track_id(track)).clip) {
            return true;
        }
    }
    return false;
}

void GridModel::nudge_playing(int steps)
{
    if (can_nudge()) {
        (void)engine_.nudge(track_id(selection().track), steps);
    }
}

void GridModel::play_clip_from(engine::TrackId track, engine::ClipId clip, double place)
{
    const auto there = project_.find_clip(clip);
    if (!there || there->timeline == nullptr) {
        (void)engine_.launch_clip_from(track, clip, place);
        return;
    }
    const engine::TimelineClip& placed = *there->timeline;
    const TimelineLoop loop = TimelineLoop::of(placed);
    double into = 0.0;
    if (placed.by_ticks()) {
        const auto of = loop.into(place);
        if (!of) {
            return;
        }
        into = *of;
    } else if (!placed.clip.audio()->offline()) {
        const std::uint32_t rate = placed.clip.audio()->audio->sample_rate();
        into = (place * rate - static_cast<double>(placed.clip.audio()->start))
               / engine::frames_per_tick(rate, project_.tempo_map().tempo_at(placed.position));
    }
    engine::Tick at = placed.position + static_cast<engine::Tick>(std::floor(into));
    if (!placed.by_ticks() && into > 0.0 && project_.tempo_map().changes_tempo()) {
        const std::uint32_t rate = placed.clip.audio()->audio->sample_rate();
        at = engine::SongRate(rate, project_.tempo_map())
                 .advance({.tick = placed.position},
                          std::llround(place * rate) - static_cast<std::int64_t>(placed.clip.audio()->start))
                 .tick;
    }
    if (into >= 0.0 && at < placed.end(project_.tempo_map()) && engine_.transport().locate(at)) {
        (void)engine_.transport().play();
    }
}

std::optional<engine::ClipId> GridModel::selected_clip() const
{
    const Selection selected = selection();
    if (selected.kind == Selection::Kind::clip) {
        const engine::Slot& slot = project_.tracks().at(selected.track).slots.at(selected.scene);
        return slot.empty() ? std::nullopt : std::optional(slot.clip->id);
    }
    if (selected.kind == Selection::Kind::track) {
        for (auto clip = timeline_clips_.rbegin(); clip != timeline_clips_.rend(); ++clip) {
            if (const auto there = project_.find_clip(*clip); there && there->timeline != nullptr) {
                return *clip;
            }
        }
    }
    return std::nullopt;
}

std::optional<double> GridModel::place_playing(engine::ClipId clip) const
{
    const auto there = project_.find_clip(clip);
    if (!there || (there->audio != nullptr && there->audio->offline())) {
        return std::nullopt;
    }
    const engine::TrackPlayback playback = engine_.playback(there->track);
    if (playback.clip != clip || playback.with_grid != (there->timeline == nullptr)) {
        return std::nullopt;
    }
    if (there->timeline != nullptr) {
        const engine::TimelineClip& placed = *there->timeline;
        const engine::TransportState state = engine_.transport().state();
        const auto into = static_cast<double>(state.tick - placed.position);
        if (into < 0.0) {
            return std::nullopt;
        }
        return placed.by_ticks()
                   ? TimelineLoop::of(placed).place(into)
                   : static_cast<double>(placed.clip.audio()->start)
                         + into
                               * engine::frames_per_tick(placed.clip.audio()->audio->sample_rate(),
                                                         state.tempo);
    }
    const auto position = track_position(there->track);
    const SlotView playing = slot(*position, there->scene);
    if (!playing.playing) {
        return std::nullopt;
    }
    // Its progress is through what plays: to the loop's end, if it loops.
    const auto through = [&playing](engine::Tick from, engine::Tick to) {
        return static_cast<double>(from) + playing.progress * static_cast<double>(to - from);
    };
    if (there->midi != nullptr) {
        const engine::MidiClip& notes = *there->midi;
        return through(notes.start, notes.loop ? notes.loop_end() : notes.region_end());
    }
    const engine::AudioClip& audio = *there->audio;
    if (!audio.stretch) {
        return through(static_cast<engine::Tick>(audio.start), static_cast<engine::Tick>(audio.region_end()));
    }
    const engine::Tick begin = audio.loop_start.value_or(audio.start_tick);
    const engine::Tick end = audio.region_end_tick();
    return through(audio.start_tick,
                   audio.loop ? begin + audio.loop_length.value_or(end - begin) : end);
}

bool GridModel::can_launch_selection() const
{
    const Selection selected = selection();
    return selected.kind == Selection::Kind::scene || selected.kind == Selection::Kind::clip
           || (selected.kind == Selection::Kind::empty_slot
               && (is_group(selected.track)
                   || slot(selected.track, selected.scene).record != SlotView::Record::no));
}

// ---- Recording into Slots ------------------------------------------------------------

namespace {

std::string bars_of(engine::Tick length, engine::Tick bar)
{
    const engine::Tick bars = std::max<engine::Tick>((length + bar - 1) / bar, 1);
    return std::to_string(bars) + (bars == 1 ? " bar" : " bars");
}

} // namespace

void GridModel::show_recording(SlotView& view, std::size_t track, std::size_t scene) const
{
    using Record = SlotView::Record;
    if (slots_ == nullptr) {
        return;
    }
    const engine::Track& column = project_.tracks()[track];
    const auto now = slots_->at(column.id, scene);
    if (!now) {
        if (slots_->can_record(column.id, scene)) {
            view.record = Record::can;
            view.stop_mark = false; // it is in the menu meanwhile
        }
        return;
    }
    view.stop_mark = false;
    const engine::TransportState transport = engine_.transport().state();
    const engine::TimeSignature signature = transport.meter.signature;
    const engine::Tick bar = signature.ticks_per_bar();
    if (now->state == SlotRecorder::State::waits) {
        view.record = Record::waits;
        view.record_words = now->left ? time_left(*now->left, signature) : "Waits";
        return;
    }
    if (now->state == SlotRecorder::State::ends) {
        // It is a clip already, that plays or not, and will be in the document in a moment.
        const engine::TrackPlayback playback = engine_.playback(column.id);
        view.filled = true;
        view.name = slots_->name_at(column.id, scene);
        view.colour = column.colour;
        view.playing = playback.clip == slots_->clip_at(column.id, scene);
        view.progress = view.playing ? playback.progress : 0.0;
        return;
    }
    const std::string bars = bars_of(now->length, bar);
    if (now->wanted > 0) {
        view.record_part = std::clamp(static_cast<double>(now->length)
                                          / static_cast<double>(now->wanted),
                                      0.0, 1.0);
    }
    if (now->left) {
        view.record = Record::ends;
        view.record_words = "Ends " + time_left(*now->left, signature);
        view.record_more = bars;
    } else {
        view.record = Record::records;
        const engine::Tick whole = now->wanted / bar;
        const engine::Tick done = std::clamp<engine::Tick>((now->length + bar - 1) / bar, 1,
                                                           std::max<engine::Tick>(whole, 1));
        view.record_words = now->wanted > 0
                                ? std::to_string(done) + " of " + std::to_string(whole)
                                : bars;
        view.record_more = now->wanted > 0 ? std::to_string(whole - done) + " left" : "open end";
    }
}

std::string GridModel::why_not_there(std::size_t track, std::size_t scene) const
{
    const engine::Track& column = project_.tracks().at(track);
    return slots_ != nullptr && slots_->at(column.id, scene)
               ? column.name + " is being recorded in that Slot."
               : "";
}

void GridModel::press_add_notes(std::size_t track, std::size_t scene)
{
    if (notes_ != nullptr) {
        notes_->press(track_id(track), scene);
    }
}

void GridModel::press_record(std::size_t track, std::size_t scene)
{
    if (slot(track, scene).record != SlotView::Record::no) {
        remark_ = slots_->press(track_id(track), scene);
    }
}

bool GridModel::has_stop_mark(std::size_t track, std::size_t scene) const
{
    const engine::Slot& slot = project_.tracks().at(track).slots.at(scene);
    return slot.empty() && slot.stop_mark;
}

std::optional<bool> GridModel::then_stops(std::size_t track, std::size_t scene) const
{
    const auto now = slots_ != nullptr ? slots_->at(track_id(track), scene) : std::nullopt;
    return now && now->state != SlotRecorder::State::ends ? std::optional(now->then_stops)
                                                          : std::nullopt;
}

void GridModel::set_then_stops(std::size_t track, std::size_t scene, bool stops)
{
    if (slots_ != nullptr) {
        slots_->set_then_stops(track_id(track), scene, stops);
    }
}

bool GridModel::can_record_scene() const
{
    using Kind = Selection::Kind;
    const Selection selected = selection();
    return slots_ != nullptr
           && (selected.kind == Kind::scene || selected.kind == Kind::clip
               || selected.kind == Kind::empty_slot)
           && (slots_->can_record_scene(selected.scene) || slots_->in_scene(selected.scene));
}

void GridModel::record_selected_scene()
{
    if (can_record_scene()) {
        remark_ = slots_->press_scene(selection().scene);
    }
}

void GridModel::record_below()
{
    using Kind = Selection::Kind;
    if (slots_ == nullptr) {
        return;
    }
    const Selection selected = selection();
    std::vector<engine::TrackId> tracks = selected_track_ids();
    if (selected.kind == Kind::clip || selected.kind == Kind::empty_slot) {
        tracks = {track_id(selected.track)};
    }
    remark_ = slots_->record_below(tracks);
}

void GridModel::press_launch(std::size_t track, std::size_t scene)
{
    release_launch(); // had it gone up unseen
    if (is_group(track)) {
        launch(track, scene);
        return;
    }
    const engine::Track& column = project_.tracks().at(track);
    const engine::Slot& slot = column.slots.at(scene);
    if (slot.empty()) {
        press_record(track, scene);
        return;
    }
    const engine::ClipId clip = slot.clip->id;
    if (engine_.press_clip(column.id, clip)) {
        pressed_.emplace(column.id, clip);
    }
}

void GridModel::release_launch()
{
    if (pressed_) {
        (void)engine_.release_clip(pressed_->first, pressed_->second);
        pressed_.reset();
    }
}

void GridModel::launch(std::size_t track, std::size_t scene)
{
    const engine::Track& column = project_.tracks().at(track);
    if (is_group(track)) {
        (void)engine_.launch_group(column.id, scene_id(scene));
    } else if (const auto& clip = column.slots.at(scene).clip.audio()) {
        (void)engine_.launch_clip(column.id, clip->id);
    } else if (const auto& midi = column.slots.at(scene).clip.midi()) {
        (void)engine_.launch_clip(column.id, midi->id);
    } else {
        press_record(track, scene);
    }
}

void GridModel::launch_scene(std::size_t scene)
{
    (void)engine_.launch_scene(project_.scenes().at(scene).id);
    move_on_from_scene(scene);
}

void GridModel::follow_pads()
{
    using Kind = Selection::Kind;
    const Selection now = selection();
    if ((now.kind == Kind::scene || now.kind == Kind::clip || now.kind == Kind::empty_slot)
        && now.scene < scene_count()) {
        engine_.controllers().set_selected_scene(scene_id(now.scene));
    }
    for (const engine::PadPress& press : engine_.controllers().take_pad_presses()) {
        const auto& scenes = project_.scenes();
        const auto& tracks = project_.tracks();
        const auto row = std::ranges::find(scenes, press.scene, &engine::Scene::id);
        if (row == scenes.end()) {
            continue;
        }
        const auto scene = static_cast<std::size_t>(row - scenes.begin());
        if (!press.track) {
            move_on_from_scene(scene);
            continue;
        }
        const auto column = std::ranges::find(tracks, *press.track, &engine::Track::id);
        if (column == tracks.end() || !column->slots.at(scene).empty()) {
            continue; // it was edited meanwhile
        }
        const auto track = static_cast<std::size_t>(column - tracks.begin());
        const SlotView view = slot(track, scene);
        if (view.record != SlotView::Record::no) {
            press_record(track, scene);
        } else if (view.stop_mark) {
            (void)engine_.stop_track(*press.track);
        }
    }
}

GridModel::PadState GridModel::pad_state(std::size_t track, std::size_t scene) const
{
    if (is_group(track)) {
        PadState most = PadState::empty;
        for (std::size_t other = track + 1; other < track_count(); ++other) {
            const auto around = groups_over(other);
            if (!is_group(other) && std::ranges::find(around, track) != around.end()) {
                most = std::max(most, pad_state(other, scene));
            }
        }
        return most;
    }
    using Record = SlotView::Record;
    const SlotView view = slot(track, scene);
    if (view.record == Record::records || view.record == Record::ends) {
        return PadState::recording;
    }
    if (view.pending || view.record == Record::waits || !view.stop_left.empty()) {
        return PadState::waiting;
    }
    return view.playing ? PadState::playing : view.filled ? PadState::filled : PadState::empty;
}

GridModel::PadState GridModel::pad_state(std::size_t scene) const
{
    PadState most = PadState::empty;
    for (std::size_t track = 0; track < track_count(); ++track) {
        if (!is_group(track)
            && project_.tracks()[track].kind != engine::TrackKind::return_track) {
            most = std::max(most, pad_state(track, scene));
        }
    }
    return most;
}

std::vector<std::optional<GridModel::PadState>>
GridModel::pad_states(const engine::PadMapping& mapping) const
{
    const auto across = static_cast<std::size_t>(mapping.across);
    std::vector<std::optional<PadState>> states(across * static_cast<std::size_t>(mapping.down));
    const auto& scenes = project_.scenes();
    const auto& tracks = project_.tracks();
    const auto from = std::ranges::find(scenes, mapping.scene.value_or(engine_.controllers().selected_scene()),
                                        &engine::Scene::id);
    const std::size_t row =
        from != scenes.end() ? static_cast<std::size_t>(from - scenes.begin()) : 0;
    const std::size_t column =
        mapping.track ? static_cast<std::size_t>(
                            std::ranges::find(tracks, *mapping.track, &engine::Track::id)
                            - tracks.begin())
                      : 0;
    for (std::size_t pad = 0; pad < states.size(); ++pad) {
        const std::size_t scene = row + pad / across;
        const std::size_t track = column + pad % across;
        if (scene >= scenes.size()) {
            break;
        }
        if (!mapping.track) {
            states[pad] = pad_state(scene);
        } else if (track < tracks.size()
                   && tracks[track].kind != engine::TrackKind::return_track) {
            states[pad] = pad_state(track, scene);
        }
    }
    return states;
}

void GridModel::move_on_from_scene(std::size_t scene)
{
    const Selection selected = selection();
    if (selects_next_scene_ && selected.kind == Selection::Kind::scene && selected.scene == scene
        && scene + 1 < project_.scenes().size()) {
        select_scene(scene + 1);
    }
}

void GridModel::set_scene_tempo(std::size_t scene, std::optional<engine::Tempo> tempo,
                                Gesture gesture)
{
    editor_.edit("Change Scene Tempo", [&] { project_.set_scene_tempo(scene, tempo); }, gesture);
}

void GridModel::set_scene_time_signature(std::size_t scene,
                                         std::optional<engine::TimeSignature> signature,
                                         Gesture gesture)
{
    editor_.edit(
        "Change Scene Time Signature",
        [&] { project_.set_scene_time_signature(scene, signature); }, gesture);
}

std::optional<engine::Tempo> GridModel::scene_tempo(std::size_t scene) const
{
    return project_.scenes().at(scene).tempo;
}

std::optional<engine::TimeSignature> GridModel::scene_time_signature(std::size_t scene) const
{
    return project_.scenes().at(scene).time_signature;
}

engine::NextAction GridModel::scene_next_action(std::size_t scene) const
{
    return project_.scenes().at(scene).next_action;
}

void GridModel::set_scene_next_action(std::size_t scene, const engine::NextAction& action,
                                      Gesture gesture)
{
    editor_.edit("Change Next Action", [&] { project_.set_scene_next_action(scene, action); },
                 gesture);
}

std::string GridModel::scene_time_label(std::size_t scene) const
{
    std::string label;
    if (const auto tempo = scene_tempo(scene)) {
        const std::int32_t hundredths = tempo->hundredths_of_bpm();
        label = std::to_string(hundredths / 100);
        if (hundredths % 100 != 0) {
            label += "." + std::to_string(hundredths % 100 / 10);
            if (hundredths % 10 != 0) {
                label += std::to_string(hundredths % 10);
            }
        }
        label += ignores_scene_tempos() ? " BPM (ignored)" : " BPM";
    }
    if (const auto signature = scene_time_signature(scene)) {
        label += (label.empty() ? "" : ", ") + std::to_string(signature->numerator) + "/"
                 + std::to_string(signature->denominator);
    }
    if (scene_next_action(scene).on) {
        label += std::string(label.empty() ? "" : ", ") + "Next Action";
    }
    return label;
}

engine::Tempo GridModel::project_tempo() const
{
    return project_.tempo();
}

engine::TimeSignature GridModel::project_time_signature() const
{
    return project_.time_signature();
}

bool GridModel::ignores_scene_tempos() const
{
    return engine_.follows_clock();
}

bool GridModel::scene_pending(std::size_t scene) const
{
    for (std::size_t track = 0; track < project_.tracks().size(); ++track) {
        if (!is_group(track) && !is_return(track) && slot(track, scene).pending) {
            return true;
        }
    }
    return false;
}

std::string GridModel::scene_pending_left(std::size_t scene) const
{
    std::optional<engine::Tick> soonest;
    for (const engine::Track& track : project_.tracks()) {
        if (scene >= track.slots.size()) {
            continue; // a Group or a Return
        }
        const engine::Slot& slot = track.slots[scene];
        const engine::TrackPlayback playback = engine_.playback(track.id);
        const bool here = !slot.empty() && playback.pending == slot.clip->id;
        if (here && playback.pending_left) {
            soonest = std::min(soonest.value_or(*playback.pending_left), *playback.pending_left);
        }
    }
    return soonest ? time_left(*soonest, engine_.transport().state().meter.signature)
                   : std::string();
}

bool GridModel::scene_plays(std::size_t scene) const
{
    bool any = false;
    for (std::size_t track = 0; track < project_.tracks().size(); ++track) {
        if (is_group(track) || is_return(track)) {
            continue;
        }
        const SlotView one = slot(track, scene);
        if (one.filled && !one.playing) {
            return false;
        }
        any = any || one.playing;
    }
    return any;
}

bool GridModel::track_plays(std::size_t track) const
{
    for (std::size_t inner = track; inner < project_.track_end(track); ++inner) {
        if (engine_.playback(track_id(inner)).clip) {
            return true;
        }
    }
    return false;
}

bool GridModel::track_waits(std::size_t track) const
{
    for (std::size_t inner = track; inner < project_.track_end(track); ++inner) {
        const engine::TrackPlayback playback = engine_.playback(track_id(inner));
        if (playback.pending || playback.stop_left || playback.back_left) {
            return true;
        }
    }
    return false;
}

bool GridModel::is_muted(std::size_t track) const
{
    return project_.tracks().at(track).mixer.mute;
}

void GridModel::stop_all()
{
    (void)engine_.stop_all();
}

void GridModel::stop_all_sound()
{
    engine_.stop_all_sound();

    struct Frozen {
        engine::TrackId track;
        engine::DeviceId device;
        std::size_t setting;
    };
    std::vector<Frozen> frozen;
    const auto look = [&frozen](const engine::Track& track) {
        for (const engine::EffectDevice* const effect : track.devices_of<engine::EffectDevice>()) {
            const auto note = [&](engine::EffectKind kind, std::size_t setting) {
                if (effect->effect == kind && effect->values[setting] != 0.0) {
                    frozen.push_back({track.id, effect->id, setting});
                }
            };
            note(engine::EffectKind::delay, engine::DelaySetting::freeze);
            note(engine::EffectKind::reverb, engine::ReverbSetting::freeze);
        }
    };
    std::ranges::for_each(project_.tracks(), look);
    look(project_.main());
    if (!frozen.empty()) {
        editor_.edit(played("Switch Freeze Off"), [&] {
            for (const Frozen& each : frozen) {
                project_.set_effect_setting(each.track, each.device, each.setting, 0.0);
            }
        });
    }
}

void GridModel::clear_sound_of_selection()
{
    if (selection().kind == Selection::Kind::main) {
        (void)engine_.clear_sound(engine::main_track);
        return;
    }
    for (const std::size_t track : selected_tracks()) {
        (void)engine_.clear_sound(track_id(track));
    }
}

void GridModel::cancel_launches()
{
    (void)engine_.cancel_launches();
    engine_.transport().stay(); // nor to a place
}

void GridModel::cancel_launch(std::size_t track)
{
    (void)engine_.cancel_launch(track_id(track));
}

void GridModel::cancel_scene_launch(std::size_t scene)
{
    (void)engine_.cancel_scene_launch(scene_id(scene));
}

void GridModel::set_stop_mark(std::size_t track, std::size_t scene, bool on)
{
    editor_.edit(on ? "Add Stop Mark" : "Remove Stop Mark",
                 [&] { project_.set_stop_mark(track_id(track), scene, on); });
}

std::string GridModel::scene_label(std::size_t scene) const
{
    const std::string& name = project_.scenes().at(scene).name;
    const std::string number = std::to_string(scene + 1);
    return name.empty() ? number : number + "  " + name;
}

void GridModel::stop(std::size_t track)
{
    (void)engine_.stop_track(project_.tracks().at(track).id);
}

void GridModel::set_launch_quantization(engine::LaunchQuantization quantization)
{
    editor_.edit(played("Change Launch Quantization"),
                 [&] { project_.set_launch_quantization(quantization); });
}

void GridModel::set_next_actions(bool on)
{
    editor_.edit(played(on ? "Turn Next Actions On" : "Turn Next Actions Off"),
                 [&] { project_.set_next_actions(on); });
}

std::vector<GridModel::NextChoiceItem> GridModel::next_choices() const
{
    using engine::NextChoice;
    std::vector<NextChoiceItem> items{
        {"Play on", {.what = NextChoice::play_on}}, {"Stop", {.what = NextChoice::stop}},
        {"Again", {.what = NextChoice::again}},     {"Previous", {.what = NextChoice::previous}},
        {"Next", {.what = NextChoice::next}},       {"First", {.what = NextChoice::first}},
        {"Last", {.what = NextChoice::last}},       {"Any", {.what = NextChoice::any}},
        {"Other", {.what = NextChoice::other}}};
    for (std::size_t scene = 0; scene < project_.scenes().size(); ++scene) {
        items.push_back({"Jump to " + scene_label(scene),
                         {.what = NextChoice::jump, .scene = scene_id(scene)}});
    }
    return items;
}

void GridModel::set_clip_launch_mode(std::size_t track, std::size_t scene,
                                     engine::LaunchMode mode)
{
    editor_.edit("Change Launch Mode", [&] {
        project_.set_clip_launch_mode(project_.clip_at(track_id(track), scene), mode);
    });
}

std::optional<engine::LaunchQuantization>
GridModel::clip_launch_quantization(std::size_t track, std::size_t scene) const
{
    const auto& slot = project_.tracks().at(track).slots.at(scene);
    if (slot.empty()) {
        throw std::invalid_argument("GridModel: the Slot holds no clip");
    }
    return slot.clip->launch_quantization;
}

void GridModel::set_clip_launch_quantization(
    std::size_t track, std::size_t scene, std::optional<engine::LaunchQuantization> quantization)
{
    editor_.edit("Change Clip Launch Quantization", [&] {
        project_.set_clip_launch_quantization(project_.clip_at(track_id(track), scene),
            quantization);
    });
}

} // namespace evenflow::app
