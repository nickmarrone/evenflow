// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/chain_model.hpp>

#include <algorithm>
#include <stdexcept>

namespace evenflow::app {

namespace {
const char* const track_gone = "That track is no longer in the Project.";
}

ChainModel::ChainModel(ProjectSession& session, engine::Engine& engine,
                       const PluginCatalog& catalog)
    : session_(session), engine_(engine), catalog_(catalog)
{
}

const engine::Track* ChainModel::find(const Target& target) const
{
    if (target.project != session_.generation()) {
        return nullptr;
    }
    const auto& tracks = session_.project().tracks();
    const auto found = std::ranges::find(tracks, target.track, &engine::Track::id);
    return found == tracks.end() ? nullptr : &*found;
}

ChainModel::View ChainModel::view() const
{
    View view;
    const GridModel::Selection selection = session_.grid().selection();
    using Kind = GridModel::Selection::Kind;
    if (selection.kind != Kind::track && selection.kind != Kind::clip
        && selection.kind != Kind::empty_slot) {
        return view;
    }
    const auto& tracks = session_.project().tracks();
    if (selection.track >= tracks.size()) {
        return view;
    }
    const engine::Track& track = tracks[selection.track];
    view.shown = true;
    view.target = {session_.generation(), track.id};
    view.track_name = track.name;
    view.takes_instrument = track.kind == engine::TrackKind::midi;
    if (track.instrument) {
        view.instrument = catalog_.status_of(*track.instrument);
        if (view.instrument->state == InstrumentStatus::State::ready
            && std::ranges::count(engine_.missing_plugins(), track.instrument->id) > 0) {
            view.instrument->state = InstrumentStatus::State::not_loaded;
            view.instrument->text += " (cannot play: it would not load)";
        }
        view.instrument_id = track.instrument->plugin_id;
    }
    return view;
}

std::string ChainModel::choose_instrument(const Target& target, const InstrumentChoice& choice)
{
    const engine::Track* track = find(target);
    if (track == nullptr) {
        return track_gone;
    }
    const engine::PluginInfo* plugin = catalog_.find(choice.format, choice.id);
    if (plugin == nullptr) {
        return "\"" + choice.name + "\" is no longer installed.";
    }
    if (track->instrument && track->instrument->format == choice.format
        && track->instrument->plugin_id == choice.id) {
        return {}; // already there: nothing to load again
    }
    try {
        (void)session_.project().set_instrument(target.track, *plugin);
    } catch (const std::invalid_argument&) {
        return track->kind == engine::TrackKind::midi
                   ? "\"" + choice.name + "\" is not an instrument."
                   : "Only a MIDI Track has an Instrument.";
    }
    engine_.update(session_.project());
    return {};
}

std::string ChainModel::remove_instrument(const Target& target)
{
    const engine::Track* track = find(target);
    if (track == nullptr) {
        return track_gone;
    }
    if (!track->instrument) {
        return {};
    }
    session_.project().remove_instrument(target.track);
    engine_.update(session_.project());
    return {};
}

} // namespace evenflow::app
