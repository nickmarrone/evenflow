// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/input_model.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::app {
namespace {

constexpr double notes_fall_per_second = 3.0;

} // namespace

const engine::Track* InputModel::find(engine::TrackId track) const
{
    const auto& tracks = editor_.project().tracks();
    const auto found = std::ranges::find(tracks, track, &engine::Track::id);
    return found != tracks.end() ? &*found : nullptr;
}

bool InputModel::shows(const engine::Track& track) const
{
    if (!track.can_record()) {
        return false;
    }
    if (engine_.recorder().is_armed(track.id)) {
        return true;
    }
    if (track.kind != engine::TrackKind::midi) {
        return track.audio_input.monitor == engine::InputMonitor::on && !track.audio_input.main;
    }
    return track.midi_input.monitor == engine::InputMonitor::on
           || recorder_.notes_in(track.id).any;
}

void InputModel::update(double seconds)
{
    std::map<std::uint32_t, double> peaks; // of the channels, each read once
    const auto peak_of = [&](std::uint32_t channel) {
        const auto [at, added] = peaks.try_emplace(channel, 0.0);
        if (added) {
            at->second = engine_.input_meters().take_peak(channel);
        }
        return at->second;
    };
    std::map<engine::TrackId, Shown> shown;
    for (const engine::Track& track : editor_.project().tracks()) {
        if (!shows(track)) {
            continue;
        }
        const auto before = shown_.find(track.id);
        Shown now = before != shown_.end() ? before->second : Shown{};
        if (track.kind == engine::TrackKind::midi) {
            const RecordModel::NotesIn notes = recorder_.notes_in(track.id);
            now.notes = std::max(notes.level, now.notes - notes_fall_per_second * seconds);
        } else if (const auto channels = engine_.recorder().taken_hardware(track.id);
                   !channels.empty()) {
            const double left = peak_of(channels.front());
            const double right = peak_of(channels.back());
            now.level.update({.peak_left = left, .peak_right = right}, seconds);
            now.clipped = std::ranges::any_of(channels, [this](std::uint32_t channel) {
                return engine_.input_meters().clipped(channel);
            });
        } else {
            now.level.update({}, seconds);
            now.clipped = false;
        }
        shown.emplace(track.id, now);
    }
    shown_ = std::move(shown);
}

InputModel::View InputModel::view(engine::TrackId id) const
{
    View view;
    const engine::Track* const track = find(id);
    if (track == nullptr
        || (track->kind != engine::TrackKind::midi && track->kind != engine::TrackKind::audio)) {
        return view;
    }
    view.notes = track->kind == engine::TrackKind::midi;
    const auto slot = slots_.on(id);
    const bool records = recorder_.records(id)
                         || (slot && slot->state == SlotRecorder::State::records);
    view.arm = !track->can_record()       ? Arm::no_input
               : !engine_.recorder().can_arm(id)     ? Arm::missing
               : records                  ? Arm::records
               : engine_.recorder().is_armed(id)     ? Arm::armed
                                          : Arm::off;
    const auto found = shown_.find(id);
    if (found == shown_.end()) {
        return view;
    }
    view.shown = true;
    view.note_level = found->second.notes;
    if (!view.notes) {
        view.stereo = engine_.recorder().taken_channels(id) == 2;
        const auto from = track->audio_input.track;
        const auto at = from ? mixer_.track_position(*from) : std::nullopt;
        view.level = at ? mixer_.track_meter(*at) : found->second.level.view();
        if (!at) {
            view.level.clipped = found->second.clipped;
        }
    }
    return view;
}

std::string InputModel::click(engine::TrackId id, bool only)
{
    const engine::Track* const track = find(id);
    if (track == nullptr) {
        return {};
    }
    const bool armed = engine_.recorder().is_armed(id);
    if (!armed || only) {
        if (!track->can_record()) {
            return track->name + " has no input. Choose one in its Input row to arm it.";
        }
        if (!engine_.recorder().can_arm(id)) {
            return "The audio device has no input \"" + track->audio_input.hardware + "\", which "
                   + track->name + " takes.";
        }
    }
    // What was armed before stays so, and can be let go (UI-154).
    if (!armed && editor_.holds_back()) {
        return {};
    }
    if (only) {
        disarm_all();
    }
    engine_.recorder().arm(id, only || !armed);
    return {};
}

std::string InputModel::switch_armed(const std::vector<engine::TrackId>& tracks)
{
    std::vector<engine::TrackId> off;
    bool any = false;
    std::string refused;
    for (const engine::TrackId id : tracks) {
        const engine::Track* const track = find(id);
        if (engine_.recorder().is_armed(id)) {
            any = true;
        } else if (engine_.recorder().can_arm(id)) {
            off.push_back(id);
        } else if (track != nullptr && refused.empty()
                   && (track->kind == engine::TrackKind::audio
                       || track->kind == engine::TrackKind::midi)) {
            refused = click(id, false); // which says why
        }
    }
    if (off.empty() && !any) {
        return refused.empty() ? "Select an Audio Track or a MIDI Track to arm it." : refused;
    }
    if (!off.empty() && editor_.holds_back()) {
        return {};
    }
    for (const engine::TrackId id : off.empty() ? tracks : off) {
        engine_.recorder().arm(id, !off.empty());
    }
    return {};
}

void InputModel::disarm_all()
{
    engine_.recorder().disarm_all();
}

void InputModel::clear_clip(engine::TrackId track)
{
    for (const std::uint32_t channel : engine_.recorder().taken_hardware(track)) {
        engine_.input_meters().clear_clip(channel);
    }
    if (const auto found = shown_.find(track); found != shown_.end()) {
        found->second.clipped = false;
    }
}

} // namespace evenflow::app
