// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/clip_curves_model.hpp>
#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/clipboard.hpp>
#include <evenflow/app/consolidator.hpp>
#include <evenflow/app/freeze_model.hpp>
#include <evenflow/app/grooves_model.hpp>
#include <evenflow/app/controller_map_model.hpp>
#include <evenflow/app/lanes_model.hpp>
#include <evenflow/app/media_relink_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/note_editor_model.hpp>
#include <evenflow/app/perform_model.hpp>
#include <evenflow/app/plugin_editors_model.hpp>
#include <evenflow/app/presets_model.hpp>
#include <evenflow/app/takes_model.hpp>
#include <evenflow/app/places_model.hpp>
#include <evenflow/app/tempo_model.hpp>
#include <evenflow/app/tempo_sync_model.hpp>
#include <evenflow/app/timeline_editor.hpp>
#include <evenflow/app/timeline_model.hpp>
#include <evenflow/app/tuning_model.hpp>

#include <filesystem>
#include <optional>

namespace evenflow::app {

// The models of the Project that is open, made for it and connected to each other: the Grid's
// and the Timeline's edits ask Modulation what ranges plugins and CV outputs have. They refer
// to the Project, so they go before it does.
struct OpenProjectModels {
    OpenProjectModels(ProjectSession& session, engine::Engine& engine, ChainModel& chain,
                      PresetsModel& presets);
    ~OpenProjectModels();

    OpenProjectModels(const OpenProjectModels&) = delete;
    OpenProjectModels& operator=(const OpenProjectModels&) = delete;

    GridModel& grid; // of the session
    MixerModel& mixer;
    RecordModel& recorder;
    InputModel& inputs;
    Clipboard clipboard;
    ModulationModel modulation;
    ControllerSwitches switches;
    ControllerMapModel controllers;
    LanesModel lanes;
    ClipCurvesModel curves;
    PerformModel perform;
    TimelineModel timeline;
    TimelineEditor timeline_editor;
    TakesModel takes;
    Consolidator consolidator;
    FreezeModel freezing;
    TempoModel tempo;
    PlacesModel places;
};

// Every model that the window shows, without the window: the one place that makes them and
// connects them, for the app and for tests.
class ProjectModels {
public:
    // All of these must outlive it. `ports` are those that the audio runs on now.
    ProjectModels(ProjectSession& session, engine::Engine& engine, const PluginCatalog& catalog,
                  const std::filesystem::path& settings_folder,
                  ChainModel::PortsSource ports = {});

    ProjectModels(const ProjectModels&) = delete;
    ProjectModels& operator=(const ProjectModels&) = delete;

    ProjectSession& session;
    engine::Engine& engine;
    const PluginCatalog& catalog;

    // These stay when another Project is opened.
    ChainModel chain;
    PluginEditorsModel editors;
    PresetsModel presets;
    GroovesModel grooves;
    ClipModel clips;
    MediaRelinkModel relink;
    NoteEditorModel notes;
    TuningModel tunings;
    TempoSyncModel tempo_sync;

    // What the controllers' buttons do, for each Project that is opened from now on.
    ControllerMapModel::Commands controller_commands;

    // Makes those of the Project that the session has now, in place of any before.
    OpenProjectModels& open();
    // To call before the session takes another Project, once nothing refers to them.
    void close() noexcept { open_.reset(); }
    // Null while no Project is open.
    [[nodiscard]] OpenProjectModels* opened() noexcept { return open_ ? &*open_ : nullptr; }

private:
    std::optional<OpenProjectModels> open_;
};

} // namespace evenflow::app
