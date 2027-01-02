// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/clipboard.hpp>

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/plugin_state_copies.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <cstddef>
#include <utility>

namespace evenflow::app {

Clipboard::Clipboard(ProjectSession& session, engine::Engine& engine, ChainModel& chain)
    : session_(session), engine_(engine), chain_(chain)
{
}

void Clipboard::hold(What what, const std::vector<const std::vector<engine::Device>*>& chains)
{
    auto held = std::make_unique<Held>(Held{.from = session_.project(), .what = std::move(what)});
    for (const std::vector<engine::Device>* const chain : chains) {
        engine::for_each_device(*chain, [&](const engine::Device& device) {
            if (const auto* const plugin = std::get_if<engine::PluginDevice>(&device)) {
                held->states.emplace(plugin->id, engine_.plugins().states_to_copy(plugin->id));
            }
        });
    }
    held_ = std::move(held);
}

void Clipboard::copy_clips(CopiedClips clips)
{
    hold(std::move(clips), {});
}

const CopiedClips* Clipboard::clips() const noexcept
{
    return held_ != nullptr ? std::get_if<CopiedClips>(&held_->what) : nullptr;
}

void Clipboard::copy_notes(Notes notes)
{
    hold(std::move(notes), {});
}

const Clipboard::Notes* Clipboard::notes() const noexcept
{
    return held_ != nullptr ? std::get_if<Notes>(&held_->what) : nullptr;
}

std::string Clipboard::copy_tracks()
{
    const engine::Project& project = session_.project();
    const Tracks tracks = project.outermost(session_.grid().selected_track_ids());
    if (tracks.empty()) {
        return "Select the tracks to copy first.";
    }
    std::vector<const std::vector<engine::Device>*> chains;
    for (const engine::TrackId track : tracks) {
        const std::size_t first = *session_.grid().track_position(track);
        for (std::size_t n = first; n < project.track_end(first); ++n) {
            chains.push_back(&project.tracks()[n].devices);
        }
    }
    hold(tracks, chains);
    return {};
}

std::string Clipboard::copy_devices()
{
    const Devices devices = chain_.view().selected;
    if (devices.empty()) {
        return "Select the devices to copy first: click one, then Shift-click another.";
    }
    std::vector<engine::Device> copied;
    for (const engine::DeviceId device : devices) {
        copied.push_back(*session_.project().track_with(device)->device(device));
    }
    hold(devices, {&copied});
    return {};
}

std::string Clipboard::copy_layer(engine::LayerId layer)
{
    const engine::Layer* const found = session_.project().layer(layer);
    if (found == nullptr) {
        return "That Layer is no longer in the Project.";
    }
    hold(layer, {&found->devices});
    return {};
}

std::string Clipboard::copy_modulator(engine::ModulatorId modulator)
{
    if (session_.project().find_modulator(modulator) == nullptr) {
        return "That CV module is no longer in the Project.";
    }
    hold(modulator, {});
    return {};
}

std::string Clipboard::holds() const
{
    if (held_ == nullptr) {
        return {};
    }
    if (const auto* const tracks = std::get_if<Tracks>(&held_->what)) {
        return tracks->size() > 1 ? "Tracks" : "Track";
    }
    if (const CopiedClips* const copied = clips()) {
        return copied->count() == 1 ? "Clip" : "Clips";
    }
    if (const Notes* const copied = notes()) {
        return copied->size() == 1 ? "Note" : "Notes";
    }
    if (const auto* const devices = std::get_if<Devices>(&held_->what)) {
        return devices->size() > 1 ? "Devices" : "Device";
    }
    if (const auto* const modulator = std::get_if<engine::ModulatorId>(&held_->what)) {
        return engine::modulator_kind_name(held_->from.modulator(*modulator).kind);
    }
    return "Layer";
}

std::string Clipboard::paste()
{
    pasted_modulator_.reset();
    if (held_ == nullptr) {
        return "Nothing has been copied yet.";
    }
    if (const CopiedClips* const copied = clips()) {
        return session_.grid().paste_clips(*copied);
    }
    if (notes() != nullptr) {
        return "Notes are pasted into the clip that the Clip tab shows.";
    }
    const PluginStateOf state_of =
        [this](engine::DeviceId device) {
        const auto found = held_->states.find(device);
        return found != held_->states.end() ? found->second : engine::PluginStates{};
    };
    if (const auto* const tracks = std::get_if<Tracks>(&held_->what)) {
        session_.grid().paste_tracks(held_->from, *tracks, state_of);
        return {};
    }
    if (const auto* const modulator = std::get_if<engine::ModulatorId>(&held_->what)) {
        return paste_modulator(*modulator);
    }
    const ChainModel::View view = chain_.view();
    if (!view.shown) {
        return "Select the track to paste into first.";
    }
    if (const auto* const devices = std::get_if<Devices>(&held_->what)) {
        return chain_.paste_devices(view.target, held_->from, *devices, state_of);
    }
    return chain_.paste_layer(view.target, held_->from, std::get<engine::LayerId>(held_->what),
                              state_of);
}

std::string Clipboard::paste_modulator(engine::ModulatorId modulator)
{
    engine::ModulatorOwner owner;
    if (const std::vector<engine::DeviceId> open = chain_.open_stacks(); !open.empty()) {
        owner = open.back();
    } else if (const ChainModel::View view = chain_.view(); view.shown) {
        owner = view.target.track;
    }
    if (held_->from.modulator(modulator).of_clips()
        && (owner.stack || !owner.track
            || !session_.project().can_add_clip_modulation(*owner.track))) {
        return "Clip Modulation goes on an Audio or MIDI Track, up to 8 of them.";
    }
    return session_.editor().edit("Paste " + holds(), [&] {
        pasted_modulator_ = session_.project().paste_modulator(held_->from, modulator, owner);
    });
}

void Clipboard::for_each_media_file(
    const std::function<void(const std::filesystem::path&)>& visit) const
{
    if (held_ == nullptr) {
        return;
    }
    const auto add = [&visit](const std::filesystem::path& file, const auto&, engine::MediaUse) {
        visit(file);
    };
    if (const auto* const clips = std::get_if<CopiedClips>(&held_->what)) {
        for (const CopiedClips::Row& row : clips->rows) {
            for (const engine::TimelineClip& clip : row.clips) {
                engine::for_each_media_file_of(clip.clip, add);
            }
        }
    }
    engine::for_each_media_file(held_->from.tracks(), add);
}

} // namespace evenflow::app
