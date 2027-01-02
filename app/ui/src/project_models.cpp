// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/project_models.hpp>

#include <optional>
#include <string>
#include <utility>

namespace evenflow::app {

OpenProjectModels::OpenProjectModels(ProjectSession& session, engine::Engine& engine,
                                     ChainModel& chain, PresetsModel& presets)
    : grid(session.grid()), mixer(session.mixer()), recorder(session.recorder()),
      inputs(session.inputs()),
      clipboard(session, engine, chain),
      modulation(session, engine,
                 [&chain](const std::optional<std::string>& output) {
                     return chain.cv_span_volts(output);
                 }),
      switches(session, engine, chain),
      controllers(session, engine, modulation, switches), lanes(session, engine, modulation), curves(session, lanes),
      perform(session, engine, mixer, chain, modulation), timeline(session.editor(), engine, grid),
      timeline_editor(session.editor(), grid, timeline),
      takes(session.editor(), engine, grid, timeline, timeline_editor),
      consolidator(session.editor(), engine, timeline_editor),
      freezing(session.editor(), engine), tempo(session.editor(), engine),
      places(session.editor(), engine)
{
    const auto surroundings = [this] { return modulation.surroundings(); };
    grid.set_surroundings(surroundings);
    recorder.set_surroundings(surroundings);
    timeline_editor.set_surroundings(surroundings);
    timeline_editor.set_open_lanes(
        [this](const engine::ModulationDestination& lane) { return lanes.is_open(lane); });
    modulation.set_default_presets(
        [&presets](const std::string& kind) { return presets.default_for(kind); });
}

OpenProjectModels::~OpenProjectModels()
{
    grid.set_surroundings({}); // the session's, which may stay
    recorder.set_surroundings({});
}

ProjectModels::ProjectModels(ProjectSession& of, engine::Engine& with,
                             const PluginCatalog& plugins,
                             const std::filesystem::path& settings_folder,
                             ChainModel::PortsSource ports)
    : session(of), engine(with), catalog(plugins),
      chain(session, engine, catalog, std::move(ports)), editors(session, engine.plugins()),
      presets(session, engine, chain, settings_folder), grooves(session, engine),
      clips(session, grooves), relink(session), notes(session, engine, grooves), tunings(session, engine, settings_folder / "Tunings"),
      tempo_sync(session, engine)
{
    grooves.set_folder(settings_folder / "Grooves");
    chain.set_default_presets(
        [this](const std::string& kind) { return presets.default_for(kind); });
}

OpenProjectModels& ProjectModels::open()
{
    open_.reset(); // first: it lets go of the Grid, which may be the same
    OpenProjectModels& made = open_.emplace(session, engine, chain, presets);
    made.controllers.set_commands(controller_commands);
    made.curves.set_selected_notes(
        [this](const engine::MidiNote& note) { return notes.is_selected(note); });
    return made;
}

} // namespace evenflow::app
