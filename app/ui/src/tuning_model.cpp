// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/tuning_model.hpp>

#include <evenflow/engine/preset.hpp>

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/plugin_host.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <variant>

namespace evenflow::app {

namespace fs = std::filesystem;

namespace {

constexpr const char* scale_ending = ".scl";
constexpr const char* mapping_ending = ".kbm";
constexpr std::uintmax_t most_bytes = 1 << 20; // more is no such file
constexpr std::uint8_t middle_c = 60;

bool ends_as(const fs::path& file, const std::string& ending)
{
    std::string has = engine::utf8(file.extension());
    std::ranges::transform(has, has.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return has == ending;
}

engine::TuningSettings::File read_file(const fs::path& file)
{
    std::error_code failed;
    const auto size = fs::file_size(file, failed);
    std::ifstream in(file, std::ios::binary);
    if (failed || !in) {
        throw std::runtime_error("It cannot be read.");
    }
    if (size > most_bytes) {
        throw std::runtime_error("It is no tuning.");
    }
    return {.name = engine::utf8(file.stem()),
            .text = {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()}};
}

std::string hertz(double value)
{
    char text[32];
    (void)std::snprintf(text, sizeof text, "%.3f", value);
    return std::string(text) + " Hz";
}

std::string about(const engine::ChosenTuning& chosen)
{
    const engine::TuningSettings& settings = chosen.settings();
    if (!settings.scale) {
        return "12 notes to the octave";
    }
    const std::size_t notes = engine::read_scale_file(settings.scale->text).cents.size();
    const engine::Tuning usual;
    const engine::Tuning& tuning = chosen.tuning() ? *chosen.tuning() : usual;
    std::string said = std::to_string(notes) + (notes == 1 ? " note, " : " notes, ");
    said += tuning.plays(middle_c) ? "C is " + hertz(tuning.frequency(middle_c)) : "C is silent";
    return settings.mapping ? said + ", keys by " + settings.mapping->name : said;
}

// What plays a track's notes and could have them by pitch bend.
struct Players {
    bool any = false;
    std::string untuned; // the first that takes no tunings, in words
};
Players players(const engine::Track& track, const engine::PluginHost& plugins)
{
    Players found;
    const auto add = [&found](bool takes, const std::string& what) {
        found.any = true;
        if (!takes && found.untuned.empty()) {
            found.untuned = what;
        }
    };
    bool instrument = false;
    engine::for_each_device(track.devices, [&](const engine::Device& device) {
        if (const auto* const plugin = std::get_if<engine::PluginDevice>(&device);
            plugin != nullptr && plugin->role == engine::PluginRole::instrument) {
            instrument = true;
            add(plugins.tunes_notes(plugin->id).value_or(true), "The Instrument on ");
        } else if (const auto* const effect = std::get_if<engine::EffectDevice>(&device);
                   effect != nullptr && effect->effect == engine::EffectKind::hardware_instrument) {
            instrument = true;
            add(false, "The Hardware Instrument on ");
        } else if (std::holds_alternative<engine::PitchGateDevice>(device)) {
            instrument = true;
        }
    });
    // Without one, they can go to a MIDI output; what goes to another track is tuned there.
    if (!instrument && track.midi_output && !track.midi_output->track) {
        add(false, "The MIDI output of ");
    }
    return found;
}

} // namespace

std::string untuned(const engine::Project& project, const engine::Track& track,
                    const engine::PluginHost& plugins)
{
    if (track.kind != engine::TrackKind::midi || track.bend_range
        || project.tuning_of(track).tuning() == nullptr) {
        return {};
    }
    const Players found = players(track, plugins);
    return found.untuned.empty() ? std::string() : found.untuned + track.name + " takes no tunings.";
}

TuningModel::TuningModel(ProjectSession& session, engine::Engine& engine, fs::path folder)
    : session_(session), engine_(engine), folder_(std::move(folder))
{
}

const engine::ChosenTuning& TuningModel::tuning_of(Of of) const
{
    const engine::Project& project = session_.project();
    return of ? project.tuning_of(project.track(*of)) : project.tuning();
}

double TuningModel::reference() const
{
    return session_.project().tuning().settings().reference_hz;
}

std::vector<TuningModel::Row> TuningModel::rows() const
{
    const engine::Project& project = session_.project();
    const auto name_of = [](const engine::ChosenTuning& chosen) {
        const auto& scale = chosen.settings().scale;
        return scale ? std::optional(scale->name) : std::nullopt;
    };
    std::vector<Row> all;
    all.push_back({.name = "The Project",
                   .scale = name_of(project.tuning()),
                   .about = about(project.tuning())});
    for (const engine::Track& track : project.tracks()) {
        if (track.kind != engine::TrackKind::midi) {
            continue;
        }
        const engine::ChosenTuning& its = project.tuning_of(track);
        all.push_back({.of = track.id,
                       .name = track.name,
                       .as_project = !track.tuning,
                       .scale = name_of(its),
                       .about = track.tuning ? about(its) : std::string(),
                       .warning = untuned(project, track, engine_.plugins()),
                       .can_bend = players(track, engine_.plugins()).any,
                       .bend_range = track.bend_range});
    }
    return all;
}

std::vector<std::string> TuningModel::names() const
{
    std::vector<std::string> all;
    std::error_code failed;
    for (fs::directory_iterator at(folder_, failed), end; !failed && at != end;
         at.increment(failed)) {
        if (ends_as(at->path(), scale_ending)) {
            all.push_back(engine::utf8(at->path().stem()));
        }
    }
    std::ranges::sort(all);
    return all;
}

engine::ChosenTuning TuningModel::read(const std::string& name) const
{
    engine::TuningSettings settings{
        .scale = read_file(folder_ / engine::path_from_utf8(name + scale_ending)),
        .reference_hz = reference()};
    const fs::path mapping = folder_ / engine::path_from_utf8(name + mapping_ending);
    if (std::error_code failed; fs::exists(mapping, failed)) {
        settings.mapping = read_file(mapping);
    }
    return engine::ChosenTuning(std::move(settings));
}

std::string TuningModel::set(Of of, std::optional<engine::ChosenTuning> tuning)
{
    return session_.editor().edit("Change Tuning", [&] {
        if (of) {
            session_.project().set_track_tuning(*of, std::move(tuning));
        } else {
            session_.project().set_tuning(std::move(tuning).value_or(engine::ChosenTuning()));
        }
    });
}

std::string TuningModel::choose(Of of, const std::string& name)
{
    try {
        return set(of, read(name));
    } catch (const std::exception& refused) {
        return name + " was not loaded: " + refused.what();
    }
}

std::string TuningModel::choose_equal(Of of)
{
    return set(of, engine::ChosenTuning(engine::TuningSettings{.reference_hz = reference()}));
}

std::string TuningModel::choose_project(engine::TrackId track)
{
    return set(track, std::nullopt);
}

fs::path TuningModel::file_of(const std::string& name, const char* ending) const
{
    return folder_ / engine::path_from_utf8(name + ending);
}

std::string TuningModel::rename(const std::string& from, const std::string& to)
{
    if (std::string refused = engine::preset_name_refused(to); !refused.empty()) {
        return refused;
    }
    std::error_code failed;
    const fs::path mapping = file_of(from, mapping_ending);
    const bool mapped = fs::exists(mapping, failed);
    if (mapped && from != to && fs::exists(file_of(to, mapping_ending), failed)) {
        return "There is a keyboard mapping \"" + to + "\" already.";
    }
    std::string trouble = rename_own_file(file_of(from, scale_ending), file_of(to, scale_ending));
    if (trouble.empty() && mapped) {
        trouble = rename_own_file(mapping, file_of(to, mapping_ending));
    }
    ++version_;
    return trouble;
}

std::string TuningModel::remove(const std::string& name, const Trash& trash)
{
    std::string trouble = remove_own_file(file_of(name, scale_ending), trash);
    std::error_code failed;
    if (const fs::path mapping = file_of(name, mapping_ending);
        trouble.empty() && fs::exists(mapping, failed)) {
        trouble = remove_own_file(mapping, trash);
    }
    ++version_;
    return trouble;
}

std::string TuningModel::load(Of of, const fs::path& file)
{
    const std::string shown = engine::utf8(file.filename());
    try {
        if (ends_as(file, mapping_ending)) {
            engine::TuningSettings settings = tuning_of(of).settings();
            if (!settings.scale) {
                return shown + " is a keyboard mapping: choose a scale for it first.";
            }
            settings.mapping = read_file(file);
            return set(of, engine::ChosenTuning(std::move(settings)));
        }
        if (!ends_as(file, scale_ending)) {
            return shown + " is no scale file (.scl) and no keyboard mapping (.kbm).";
        }
        engine::TuningSettings settings{.scale = read_file(file), .reference_hz = reference()};
        fs::path beside = file;
        beside.replace_extension(mapping_ending);
        if (std::error_code failed; fs::exists(beside, failed)) {
            settings.mapping = read_file(beside);
        }
        const engine::ChosenTuning read(settings); // before anything is kept
        engine::make_folders_durably(folder_);
        const auto keep = [this, &file](const engine::TuningSettings::File& each,
                                        const char* ending) {
            engine::write_file_durably(
                folder_ / engine::path_from_utf8(engine::utf8(file.stem()) + ending), each.text);
        };
        keep(*settings.scale, scale_ending);
        if (settings.mapping) {
            keep(*settings.mapping, mapping_ending);
        }
        ++version_;
        return set(of, read);
    } catch (const std::exception& refused) {
        return shown + " was not loaded: " + refused.what();
    }
}

std::string TuningModel::set_reference(double hz)
{
    if (std::isnan(hz)) {
        return "The reference is from 400 to 480 Hz.";
    }
    const double held =
        std::clamp(hz, engine::Tuning::least_reference, engine::Tuning::most_reference);
    if (held == reference()) {
        return {};
    }
    const auto moved = [held](const engine::ChosenTuning& from) {
        engine::TuningSettings settings = from.settings();
        settings.reference_hz = held;
        return engine::ChosenTuning(std::move(settings));
    };
    return session_.editor().edit("Change Reference", [&] {
        engine::Project& project = session_.project();
        project.set_tuning(moved(project.tuning()));
        std::vector<std::pair<engine::TrackId, engine::ChosenTuning>> own;
        for (const engine::Track& track : project.tracks()) {
            if (track.tuning) {
                own.emplace_back(track.id, moved(*track.tuning));
            }
        }
        for (auto& [track, tuning] : own) {
            project.set_track_tuning(track, std::move(tuning));
        }
    });
}

std::string TuningModel::set_bend_range(engine::TrackId track, std::optional<double> semitones)
{
    return session_.editor().edit("Change Tuning by Pitch Bend", [&] {
        session_.project().set_track_bend_range(track, semitones);
    });
}

} // namespace evenflow::app
