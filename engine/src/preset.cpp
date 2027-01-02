// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/preset.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/project_file.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace evenflow::engine {

namespace fs = std::filesystem;

namespace {

constexpr const char* document_name = "preset.json";

// An empty Project whose ids are none of those in `beside`: what still names something there
// names nothing here.
Project apart_from(const Project& beside)
{
    Project content(fs::path{}, 1);
    content.skip_ids_of(beside);
    return content;
}

bool goes_on_midi_track(const Device& device)
{
    return takes_instrument_position(device) || is_midi_effect(device);
}

char lower(char c) noexcept
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string read_file(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (!in.is_open() || in.bad()) {
        throw ProjectFileError("The preset's file " + utf8(file.filename())
                               + " cannot be read.");
    }
    return bytes;
}

} // namespace

const Device* Preset::device() const noexcept
{
    const auto* const id = std::get_if<DeviceId>(&what);
    const Track* const track = id != nullptr ? content.track_with(*id) : nullptr;
    return track != nullptr ? track->device(*id) : nullptr;
}

const Modulator* Preset::modulator() const noexcept
{
    const auto* const id = std::get_if<ModulatorId>(&what);
    return id != nullptr ? content.find_modulator(*id) : nullptr;
}

bool has_presets(const Device& device) noexcept
{
    return std::holds_alternative<EffectDevice>(device)
           || std::holds_alternative<PluginDevice>(device)
           || std::holds_alternative<StackDevice>(device);
}

Preset make_preset(const Project& project, DeviceId device,
                   const std::function<PluginStates(DeviceId)>& states)
{
    const Track* const holds = project.track_with(device);
    if (holds == nullptr) {
        throw std::out_of_range("Preset: no such device");
    }
    const Device& original = *holds->device(device);
    if (!has_presets(original)) {
        throw std::invalid_argument("Preset: that device has none");
    }
    Preset preset{.content = apart_from(project), .what = device};
    // On a track with notes, for what they move (VOX-2), if it was on one.
    const TrackId track = goes_on_midi_track(original) || holds->kind == TrackKind::midi ? preset.content.add_midi_track("Preset")
                                                       : preset.content.add_audio_track("Preset");
    const DeviceId copy =
        preset.content.paste_devices(project, {device}, track, std::nullopt, std::nullopt).front();
    preset.what = copy;
    preset.content.clear_automation(); // which is the song's, not the device's

    // In the same order as the originals.
    std::vector<DeviceId> plugins;
    const std::vector<Device> alone{original};
    for_each_device(alone, [&plugins](const Device& each) {
        if (std::holds_alternative<PluginDevice>(each)) {
            plugins.push_back(id_of(each));
        }
    });
    std::size_t n = 0;
    std::vector<DeviceId> all;
    for_each_device(preset.content.track(track).devices,
                    [&all](const Device& each) { all.push_back(id_of(each)); });
    for (const DeviceId id : all) {
        const Device& each = *preset.content.track(track).device(id);
        if (std::holds_alternative<EffectDevice>(each)) {
            preset.content.change_device<EffectDevice>(track, id, [](EffectDevice& effect) {
                effect.in_b = false;
                effect.other.clear();
            });
        } else if (std::holds_alternative<PluginDevice>(each)) {
            preset.content.change_device<PluginDevice>(
                track, id, [](PluginDevice& plugin) { plugin.in_b = false; });
            preset.states[id].present = states(plugins.at(n++)).present;
        }
    }
    // Neither whether the device itself is on is a setting of its (DEV-3), nor what the user
    // calls it (DEV-9).
    const auto switch_on = [](auto& its) {
        its.enabled = true;
        if constexpr (requires { its.own_name; }) {
            its.own_name.clear();
        }
    };
    if (std::holds_alternative<EffectDevice>(original)) {
        preset.content.change_device<EffectDevice>(track, copy, switch_on);
    } else if (std::holds_alternative<PluginDevice>(original)) {
        preset.content.change_device<PluginDevice>(track, copy, switch_on);
    } else {
        preset.content.change_device<StackDevice>(track, copy, switch_on);
    }
    return preset;
}

Preset make_preset(const Project& project, ModulatorId modulator)
{
    Preset preset{.content = apart_from(project), .what = modulator};
    const std::optional<TrackId> holds = project.modulator_owner(modulator).track;
    const bool notes = holds && *holds != main_track
                       && project.track(*holds).kind == TrackKind::midi;
    const TrackId track = notes ? preset.content.add_midi_track("Preset")
                                : preset.content.add_audio_track("Preset");
    preset.what = preset.content.paste_modulator(project, modulator, track);
    preset.content.clear_automation();
    return preset;
}

std::string preset_kind(const Device& device)
{
    if (const auto* const effect = std::get_if<EffectDevice>(&device)) {
        return std::string(effect_type(effect->effect).key);
    }
    if (const auto* const stack = std::get_if<StackDevice>(&device)) {
        return stack->role == StackRole::instrument ? "instrument-stack" : "effect-stack";
    }
    if (const auto* const plugin = std::get_if<PluginDevice>(&device)) {
        // The plugin's id is whatever its maker chose. What cannot be in the name of a
        // folder is written as its number.
        std::string kind = plugin->format == PluginFormat::clap ? "clap-" : "vst3-";
        for (const char c : plugin->plugin_id) {
            const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                               || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
            if (plain) {
                kind += c;
            } else {
                constexpr std::string_view digits = "0123456789abcdef";
                const auto byte = static_cast<unsigned char>(c);
                kind += '%';
                kind += digits[byte >> 4U];
                kind += digits[byte & 15U];
            }
        }
        return kind + "~"; // a name may not end with a dot
    }
    return {};
}

std::string preset_kind(const Modulator& modulator)
{
    return "modulator-" + std::string(modulator_kind_word(modulator.kind));
}

std::string preset_name_refused(std::string_view name)
{
    if (name.empty()) {
        return "Give the preset a name.";
    }
    if (name.size() > 100) {
        return "That name is too long.";
    }
    if (std::ranges::any_of(name, [](char c) {
            return static_cast<unsigned char>(c) < 32 || c == 127
                   || std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos;
        })) {
        return "A name cannot have / \\ : * ? \" < > or | in it.";
    }
    if (name.front() == ' ' || name.front() == '.' || name.back() == ' ' || name.back() == '.') {
        return "A name cannot begin or end with a space or a dot.";
    }
    // Windows has devices by these names, whatever comes after a dot.
    std::string stem(name.substr(0, name.find('.')));
    std::ranges::transform(stem, stem.begin(), lower);
    constexpr std::array reserved{"con", "prn", "aux", "nul"};
    const bool port = stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt"))
                      && stem.back() >= '0' && stem.back() <= '9';
    if (port || std::ranges::find(reserved, stem) != reserved.end()) {
        return "That name is kept for the system.";
    }
    return {};
}

void write_preset(const fs::path& folder, const Preset& preset)
{
    // Beside it, hidden from presets_in(), until it is whole.
    const auto beside = [&folder](const char* suffix) {
        return folder.parent_path() / path_from_utf8("." + utf8(folder.filename()) + suffix);
    };
    const fs::path coming = beside(".new");
    const fs::path going = beside(".old");
    fs::remove_all(coming);
    make_folders_durably(coming);
    for (const auto& [device, states] : preset.states) {
        if (states.present) {
            make_folders_durably(coming / "state");
            write_file_durably(coming / "state" / plugin_state_file_name(device, false),
                               *states.present);
        }
    }
    write_file_durably(coming / document_name, project_document(preset.content));

    fs::remove_all(going);
    const bool replaces = fs::exists(folder);
    if (replaces) {
        fs::rename(folder, going);
    }
    try {
        fs::rename(coming, folder);
    } catch (...) {
        std::error_code ignored;
        if (replaces) {
            fs::rename(going, folder, ignored);
        }
        throw;
    }
    flush_folder(folder.parent_path());
    std::error_code ignored;
    fs::remove_all(going, ignored);
}

Preset read_preset(const fs::path& folder)
{
    const std::string document = read_file(folder / document_name);
    std::optional<Project> content;
    try {
        content = read_project_document(document, folder);
    } catch (const NewerProjectError&) {
        throw ProjectFileError("This preset was saved by a newer version of Evenflow.");
    }
    if (content->tracks().size() != 1) {
        throw ProjectFileError("This is not a preset.");
    }
    const Track& track = content->tracks().front();
    if (track.devices.size() + track.modulators.size() != 1) {
        throw ProjectFileError("This is not a preset.");
    }
    Preset preset{.content = *content, .what = ModulatorId{}};
    if (!track.modulators.empty()) {
        preset.what = track.modulators.front().id;
        return preset;
    }
    if (!has_presets(track.devices.front())) {
        throw ProjectFileError("This is not a preset.");
    }
    preset.what = id_of(track.devices.front());
    for (const DeviceId plugin : plugin_devices(preset.content)) {
        const fs::path file = folder / "state" / plugin_state_file_name(plugin, false);
        PluginStates& states = preset.states[plugin];
        if (fs::exists(file)) {
            states.present = read_file(file);
        }
    }
    return preset;
}

std::vector<PresetEntry> presets_in(const fs::path& presets, std::string_view kind)
{
    std::vector<PresetEntry> entries;
    std::error_code ec;
    for (fs::directory_iterator each(presets / path_from_utf8(kind), ec), end;
         !ec && each != end; each.increment(ec)) {
        std::string name = utf8(each->path().filename());
        std::error_code ignored;
        if (name.starts_with(".") || !each->is_directory(ignored)) {
            continue;
        }
        PresetEntry entry{.name = std::move(name), .folder = each->path(), .unreadable = {}};
        try {
            const Preset preset = read_preset(entry.folder);
            const Device* const device = preset.device();
            if ((device != nullptr ? preset_kind(*device) : preset_kind(*preset.modulator()))
                != kind) {
                entry.unreadable = "It is a preset for something else.";
            }
        } catch (const std::exception& problem) {
            entry.unreadable = problem.what();
        }
        entries.push_back(std::move(entry));
    }
    std::ranges::sort(entries, [](const PresetEntry& a, const PresetEntry& b) {
        const bool before = std::ranges::lexicographical_compare(a.name, b.name, {}, lower, lower);
        const bool after = std::ranges::lexicographical_compare(b.name, a.name, {}, lower, lower);
        return before || (!after && a.name < b.name);
    });
    return entries;
}

} // namespace evenflow::engine
