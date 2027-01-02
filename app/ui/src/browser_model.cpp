// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/browser_model.hpp>

#include "plain_text.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/note_editor_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/timeline_editor.hpp>
#include <evenflow/engine/effect_type.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <utility>

namespace evenflow::app {
namespace {

using Item = BrowserModel::Item;
using Kind = GridModel::Selection::Kind;
using namespace std::chrono_literals;

// How old a list may be of what does not tell when it changes.
constexpr auto lists_last = 1s;

const char* const no_slices = "A groove moves notes, or the slices of an audio clip in Slices.";

std::string minutes(double seconds)
{
    const auto whole = static_cast<long long>(std::llround(seconds));
    char text[32];
    (void)std::snprintf(text, sizeof text, "%lld:%02lld", whole / 60, whole % 60);
    return text;
}

std::string one_decimal(double value)
{
    char text[32];
    (void)std::snprintf(text, sizeof text, "%.1f", value);
    return text;
}

std::string rate_text(std::uint32_t rate)
{
    return rate % 1000 == 0 ? std::to_string(rate / 1000) + " kHz"
                            : one_decimal(rate / 1000.0) + " kHz";
}

const char* word_of(engine::PluginFormat format)
{
    return format == engine::PluginFormat::clap ? "CLAP" : "VST3";
}

std::string joined(const std::vector<std::string>& words, const char* between)
{
    std::string all;
    for (const std::string& word : words) {
        all += (all.empty() ? "" : between) + word;
    }
    return all;
}

// Each name once in lower case, and not for each comparison: there may be 100 000 sounds.
std::vector<Item> by_name(std::vector<Item> all)
{
    std::vector<std::pair<std::string, std::size_t>> order;
    order.reserve(all.size());
    for (const Item& item : all) {
        order.emplace_back(lower(item.name), order.size());
    }
    std::ranges::sort(order);
    std::vector<Item> sorted;
    sorted.reserve(all.size());
    for (const auto& [name, place] : order) {
        sorted.push_back(std::move(all[place]));
    }
    return sorted;
}

} // namespace

BrowserModel::BrowserModel(BrowserLibrary& library, ProjectModels& models)
    : library_(library), models_(models), session_(models.session), grid_(models.opened()->grid),
      timeline_(models.opened()->timeline_editor)
{
}

// ---- The lists ----------------------------------------------------------------------------

std::vector<Item> BrowserModel::list_sounds() const
{
    std::vector<Item> all;
    for (const SoundIndex::Folder& folder : library_.sounds().folders()) {
        const std::string top = engine::utf8(folder.path.filename());
        std::filesystem::path in; // of the one before, which most are in too
        std::string where = top;
        for (const SoundFile& file : *folder.files) {
            Item item{.name = engine::utf8(file.path.stem()),
                      .right = file.midi        ? "MIDI"
                               : file.bpm > 0.0 ? one_decimal(file.bpm)
                                                : minutes(file.seconds),
                      .about = {},
                      .key = file.content,
                      .what = Sound{file.path, file.midi}};
            if (std::filesystem::path now = file.path.parent_path(); now.native() != in.native()) {
                const std::string inside = engine::utf8(now.lexically_relative(folder.path));
                where = inside != "." ? top + " / " + inside : top;
                in = std::move(now);
            }
            item.about = {file.midi ? "MIDI file"
                                    : minutes(file.seconds) + ", " + rate_text(file.sample_rate)
                                          + (file.channels == 1 ? ", mono" : ", stereo")
                                          + (file.bpm > 0.0 ? ", " + one_decimal(file.bpm) + " BPM"
                                                            : std::string()),
                          where};
            all.push_back(std::move(item));
        }
    }
    return by_name(std::move(all));
}

std::vector<Item> BrowserModel::list_devices() const
{
    using Own = OwnDevice::Kind;
    std::vector<Item> all;
    const auto add = [&all](std::string name, const char* what, OwnDevice device) {
        std::string key = "device:" + name;
        all.push_back({.name = std::move(name), .right = what, .about = {what},
                       .key = std::move(key), .what = device});
    };
    for (const engine::EffectType& type : engine::effect_types()) {
        if (type.instrument) {
            add(std::string(type.name), "Instrument", {.kind = Own::hardware_instrument});
        } else {
            add(std::string(type.name), type.notes ? "MIDI effect" : "Effect",
                {.kind = Own::effect, .effect = type.kind});
        }
    }
    add("Effect Stack", "Effect", {.kind = Own::effect_stack});
    add("Instrument Stack", "Instrument", {.kind = Own::instrument_stack});
    add("CV level", "CV", {.kind = Own::cv_level});
    add("Clock", "CV", {.kind = Own::clock});
    return by_name(std::move(all));
}

std::vector<Item> BrowserModel::list_plugins() const
{
    std::vector<Item> all;
    for (const engine::PluginInfo& plugin : models_.catalog.plugins()) {
        if (!engine::is_instrument(plugin) && !engine::is_audio_effect(plugin)) {
            continue;
        }
        const std::string what = std::string(engine::is_instrument(plugin) ? "Instrument" : "Effect")
                                 + ", " + word_of(plugin.format);
        all.push_back({.name = plugin.name,
                       .right = plugin.vendor,
                       .about = {what, plugin.vendor.empty() ? std::string() : "By " + plugin.vendor},
                       .key = std::string("plugin:") + word_of(plugin.format) + ":" + plugin.id,
                       .what = Plugin{plugin}});
    }
    return by_name(std::move(all));
}

std::vector<Item> BrowserModel::list_presets() const
{
    std::vector<Item> all;
    const auto add = [&all](const std::string& of, Preset preset, std::string maker) {
        const char* const from = preset.from == Preset::From::evenflow ? "Evenflow's"
                                 : preset.from == Preset::From::user   ? "Yours"
                                                                       : "Of the plugin";
        std::string name = preset.name;
        std::string key = "preset:" + preset.kind + ":" + from + ":" + name;
        all.push_back({.name = std::move(name),
                       .right = of,
                       .about = {of, maker.empty() ? std::string(from) : "By " + maker},
                       .key = std::move(key),
                       .what = std::move(preset)});
    };
    for (const auto which : {PresetsModel::Of::instruments, PresetsModel::Of::midi_effects,
                             PresetsModel::Of::effects}) {
        for (const PresetsModel::Group& group : models_.presets.groups(which)) {
            for (const std::string& name : group.built_in) {
                add(group.name, {.kind = group.kind, .name = name, .from = Preset::From::evenflow},
                    {});
            }
            for (const engine::PresetEntry& entry : group.presets) {
                add(group.name, {.kind = group.kind, .name = entry.name}, {});
            }
        }
    }
    for (const engine::PluginPreset& own : library_.plugin_presets()) {
        Preset preset{.kind = {}, .name = own.name, .from = Preset::From::plugin, .own = own};
        const engine::PluginInfo* const plugin = plugin_for(preset);
        if (plugin == nullptr) {
            continue; // it is not installed
        }
        preset.kind = engine::preset_kind(
            engine::PluginDevice{.format = plugin->format, .plugin_id = plugin->id});
        add(plugin->name, std::move(preset), own.maker);
        if (!own.features.empty()) {
            all.back().about.push_back(joined(own.features, ", "));
        }
    }
    return by_name(std::move(all));
}

std::vector<Item> BrowserModel::list_grooves() const
{
    std::vector<Item> all;
    using From = GroovesModel::From;
    for (GroovesModel::Choice& each : models_.grooves.choices()) {
        const bool in_project = each.from == From::project;
        const char* const whose = each.from == From::evenflow ? "Evenflow"
                                  : in_project                ? "this Project"
                                                              : "yours";
        all.push_back({.name = each.groove.name,
                       .right = each.from == From::evenflow ? "Evenflow's"
                                : in_project                ? "This Project's"
                                                            : "Yours",
                       .about = {std::string("Groove of ") + whose},
                       // Another than yours of that name.
                       .key = (in_project ? "groove of a Project:" : "groove:") + each.groove.name,
                       .what = std::move(each)});
    }
    return all;
}

std::vector<Item> BrowserModel::list_tunings() const
{
    std::vector<Item> all;
    for (const std::string& name : models_.tunings.names()) {
        all.push_back({.name = name,
                       .right = "Scale",
                       .about = {"Tuning of yours"},
                       .key = "tuning:" + name,
                       .what = Scale{}});
    }
    return all;
}

std::vector<Item> BrowserModel::list_media() const
{
    const engine::Project& project = session_.project();
    std::map<std::filesystem::path, std::vector<Found>> uses;
    for (const engine::Track& track : project.tracks()) {
        for (std::size_t scene = 0; scene < track.slots.size(); ++scene) {
            const engine::Slot& slot = track.slots[scene];
            if (slot.empty() || slot.clip.audio() == nullptr) {
                continue;
            }
            uses[slot.clip.audio()->file].push_back(
                {.kind = Found::Kind::clip,
                 .name = slot.clip->name,
                 .what = "Clip",
                 .where = track.name + ", Scene " + std::to_string(scene + 1),
                 .track = track.id,
                 .clip = slot.clip->id,
                 .scene = project.scenes().at(scene).id});
        }
        for (const engine::TimelineClip& clip : track.timeline) {
            if (clip.clip.audio() == nullptr) {
                continue;
            }
            uses[clip.clip.audio()->file].push_back(
                {.kind = Found::Kind::clip,
                 .name = clip.clip->name,
                 .what = "Clip",
                 .where = track.name + ", bar "
                          + std::to_string(engine::bar_beat_tick(clip.position,
                                                                 project.tempo_map().meter_at(
                                                                     clip.position))
                                               .bar),
                 .track = track.id,
                 .clip = clip.id(),
                 .position = clip.position});
        }
    }
    std::vector<Item> all;
    for (auto& [file, places] : uses) {
        std::vector<std::string> where;
        for (std::size_t n = 0; n < std::min<std::size_t>(places.size(), 3); ++n) {
            where.push_back(places[n].where);
        }
        if (places.size() > where.size()) {
            where.push_back("and " + std::to_string(places.size() - where.size()) + " more");
        }
        all.push_back({.name = engine::utf8(file.filename()),
                       .right = places.size() == 1 ? "1 use"
                                                   : std::to_string(places.size()) + " uses",
                       .about = {joined(where, "; ")},
                       .key = {},
                       .what = Media{std::move(places)}});
    }
    return by_name(std::move(all));
}

std::vector<Item> BrowserModel::list(Section section) const
{
    switch (section) {
    case Section::sounds: return list_sounds();
    case Section::devices: return list_devices();
    case Section::plugins: return list_plugins();
    case Section::presets: return list_presets();
    case Section::grooves: return list_grooves();
    case Section::tunings: return list_tunings();
    case Section::project: return list_media();
    }
    return {};
}

std::string BrowserModel::source_of(Section section) const
{
    const auto numbers = [](auto... values) { return ((std::to_string(values) + ",") + ...); };
    switch (section) {
    case Section::sounds: return numbers(library_.sounds().version());
    case Section::devices: return "all";
    case Section::plugins: return numbers(models_.catalog.plugins().size(), looked_);
    case Section::presets:
        return numbers(library_.presets_version(), models_.catalog.plugins().size(), looked_);
    case Section::grooves: return numbers(looked_, models_.grooves.version(), session_.project().grooves().size());
    case Section::tunings: return numbers(looked_, models_.tunings.version());
    case Section::project: return {}; // it is listed again now and then
    }
    return {};
}

bool BrowserModel::bring_up_to_date(Section section, std::chrono::steady_clock::time_point now)
{
    Listed& listed = lists_[static_cast<std::size_t>(section)];
    std::string from = std::to_string(library_.marks().version()) + ";" + source_of(section);
    const bool tells = section != Section::project;
    if (from == listed.made_from && (tells || now - listed.at < lists_last)) {
        return false;
    }
    listed.made_from = std::move(from);
    listed.at = now;
    listed.items = list(section);
    listed.search.clear();
    listed.search.reserve(listed.items.size());
    for (const Item& item : listed.items) {
        const BrowserMarks::Marks& marks = library_.marks().of(item.key);
        listed.search.add(item.name, item.right + " " + joined(item.about, " ") + " "
                                         + joined(marks.tags, " ")
                                         + (marks.favourite ? " favourite" : ""));
    }
    return true;
}

std::vector<Found> BrowserModel::named(const std::string& text, std::size_t most)
{
    const NameMatch wanted(text);
    if (wanted.empty()) {
        return {};
    }
    struct Ranked {
        int rank = 0;
        std::size_t section = 0;
        std::size_t item = 0;
    };
    std::vector<Ranked> ranked;
    bool shown_changed = false;
    for (std::size_t n = 0; n < sections; ++n) {
        const auto section = static_cast<Section>(n);
        if (section == Section::project) {
            continue;
        }
        shown_changed = bring_up_to_date(section, std::chrono::steady_clock::now()) || shown_changed;
        const auto& items = lists_[n].items;
        for (std::size_t item = 0; item < items.size(); ++item) {
            if (const auto rank = wanted.rank(items[item].name)) {
                ranked.push_back({*rank, n, item});
            }
        }
    }
    if (shown_changed) {
        find(); // what is shown goes by these lists
        listed_for_find_ = true;
    }
    std::ranges::stable_sort(ranked, {}, &Ranked::rank);
    ranked.resize(std::min(ranked.size(), most));
    std::vector<Found> found;
    found.reserve(ranked.size());
    for (const Ranked& each : ranked) {
        const Item& item = lists_[each.section].items[each.item];
        static constexpr std::array<const char*, sections> kinds{
            "Sound", "Device", "Plugin", "Preset", "Groove", "Tuning", ""};
        const bool sound = std::holds_alternative<Sound>(item.what);
        const std::string of = sound && item.about.size() > 1 ? item.about[1] : item.right;
        found.push_back({.kind = Found::Kind::browser,
                         .name = item.name,
                         .what = kinds.at(each.section),
                         .where = of.empty() ? "Browser" : "Browser: " + of,
                         .section = each.section,
                         .key = item.key});
    }
    return found;
}

bool BrowserModel::refresh(std::chrono::steady_clock::time_point now)
{
    bool changed = bring_up_to_date(section_, now);
    if (!text_.empty()) {
        for (std::size_t n = 0; n < sections; ++n) {
            changed = bring_up_to_date(static_cast<Section>(n), now) || changed;
        }
    }
    if (changed) {
        find();
    }
    return std::exchange(listed_for_find_, false) || changed;
}

void BrowserModel::find()
{
    if (!text_.empty()) {
        for (std::size_t n = 0; n < sections; ++n) {
            auto found = lists_[n].search.find(text_);
            counts_[n] = found.size();
            if (n == static_cast<std::size_t>(section_)) {
                found_ = std::move(found);
            }
        }
    } else {
        found_ = lists_[static_cast<std::size_t>(section_)].search.find({});
    }
    if (swap_ && swap_->device && section_ == Section::presets) {
        std::erase_if(found_, [this](std::size_t n) {
            return std::get<Preset>(items()[n].what).kind != swap_->kind;
        });
    }
}

void BrowserModel::show(Section section)
{
    if (section != section_) {
        end_swap();
    }
    section_ = section;
    (void)refresh();
    find();
}

void BrowserModel::search(const std::string& text)
{
    text_ = std::string(trimmed(text));
    (void)refresh();
    find();
}

void BrowserModel::look_again()
{
    ++looked_;
    library_.look_again();
}

std::optional<std::size_t> BrowserModel::count(Section section) const
{
    return text_.empty() ? std::nullopt
                         : std::optional(counts_[static_cast<std::size_t>(section)]);
}

std::string BrowserModel::summary() const
{
    return text_.empty() ? std::to_string(size()) + (size() == 1 ? " thing" : " things")
                         : std::to_string(size()) + " found";
}

std::string BrowserModel::remark() const
{
    const auto& folders = library_.sounds().folders();
    if (section_ == Section::sounds) {
        for (const auto& [state, says] :
             {std::pair{SoundIndex::State::missing, " is missing"},
              std::pair{SoundIndex::State::silent, " does not answer"},
              std::pair{SoundIndex::State::reading, " is being read"}}) {
            const auto found = std::ranges::find(folders, state, &SoundIndex::Folder::state);
            if (found != folders.end()) {
                return engine::utf8(found->path.filename()) + says;
            }
        }
        return folders.empty()       ? "Add a folder with sounds"
               : folders.size() == 1 ? "in 1 folder"
                                     : "in " + std::to_string(folders.size()) + " folders";
    }
    if (section_ == Section::presets && library_.finding_presets()) {
        return "Asking the plugins";
    }
    return {};
}

const BrowserMarks::Marks& BrowserModel::marks(const Item& item) const
{
    return library_.marks().of(item.key);
}

std::string BrowserModel::set_favourite(const Item& item, bool on)
{
    return library_.marks().set_favourite(std::string(item.key), on);
}

std::string BrowserModel::set_tags(const Item& item, const std::string& separated_by_commas)
{
    std::vector<std::string> tags;
    for (std::size_t from = 0; from <= separated_by_commas.size();) {
        const std::size_t to =
            std::min(separated_by_commas.find(',', from), separated_by_commas.size());
        tags.push_back(separated_by_commas.substr(from, to - from));
        from = to + 1;
    }
    return library_.marks().set_tags(std::string(item.key), tags);
}

// ---- Putting it somewhere -----------------------------------------------------------------

bool BrowserModel::goes_in_chain(const Item& item)
{
    return std::holds_alternative<OwnDevice>(item.what) || std::holds_alternative<Plugin>(item.what)
           || std::holds_alternative<Preset>(item.what);
}

const engine::PluginInfo* BrowserModel::plugin_for(const Preset& preset) const
{
    return preset.own ? models_.catalog.find(preset.own->format, preset.own->plugin) : nullptr;
}

std::string BrowserModel::refused(const Item& item, const Place& place) const
{
    using At = Place::Kind;
    if (std::holds_alternative<Media>(item.what)) {
        return "It is in the Project already. Return goes to where it is used.";
    }
    const bool has_track = place.kind == At::slot || place.kind == At::track
                           || place.kind == At::timeline;
    const auto& tracks = session_.project().tracks();
    const engine::Track* const track =
        has_track && place.track < tracks.size() ? &tracks[place.track] : nullptr;
    if (const auto* const sound = std::get_if<Sound>(&item.what)) {
        if (place.kind == At::free || (place.kind == At::timeline && track != nullptr)) {
            return {}; // where the row is of another kind, a new track takes it
        }
        if (place.kind != At::slot || track == nullptr) {
            return "A sound goes into a Slot or on the Timeline.";
        }
        if (track->kind == engine::TrackKind::group || track->kind == engine::TrackKind::return_track) {
            return track->kind == engine::TrackKind::group ? "A Group holds no clips."
                                                           : "A Return holds no clips.";
        }
        const bool midi = track->kind == engine::TrackKind::midi;
        return midi == sound->midi ? std::string()
               : midi              ? "A MIDI Track takes MIDI files only."
                                   : "An Audio Track takes sounds only.";
    }
    if (goes_in_chain(item)) {
        return place.kind == At::chain || track != nullptr
                   ? std::string()
                   : "A Device goes on a track or into its Chain.";
    }
    if (std::holds_alternative<Scale>(item.what)) {
        return track != nullptr && track->kind == engine::TrackKind::midi
                   ? std::string()
                   : "A tuning goes on a MIDI Track; the Project's is chosen in File, Tuning.";
    }
    // A groove.
    if (track == nullptr) {
        return "A groove goes on a clip or a track.";
    }
    if (place.kind == At::slot
        && (place.scene >= track->slots.size() || track->slots[place.scene].empty())) {
        return "There is no clip in this Slot.";
    }
    const std::vector<engine::ClipId> clips = clips_at(place);
    const bool any = std::ranges::any_of(clips, [this](engine::ClipId id) { return has_grooves(id); });
    return !clips.empty() && !any ? no_slices : std::string();
}

// Of a place for a groove: the clip of a Slot, the one there on the Timeline, or all of a track.
std::vector<engine::ClipId> BrowserModel::clips_at(const Place& place) const
{
    const engine::Project& project = session_.project();
    const engine::Track& its = project.tracks().at(place.track);
    if (place.kind == Place::Kind::slot) {
        return {its.slots.at(place.scene).clip->id};
    }
    std::vector<engine::ClipId> clips;
    if (place.kind != Place::Kind::timeline) {
        for (const engine::Slot& slot : its.slots) {
            if (!slot.empty()) {
                clips.push_back(slot.clip->id);
            }
        }
    }
    for (const engine::TimelineClip& clip : its.timeline) {
        if (place.kind == Place::Kind::track
            || (clip.position <= place.at && place.at < clip.end(project.tempo_map()))) {
            clips.push_back(clip.id());
        }
    }
    return clips;
}

// A MIDI clip, or an audio clip in Slices (GRV-6).
bool BrowserModel::has_grooves(engine::ClipId id) const
{
    const auto clip = session_.project().find_clip(id);
    return clip
           && (clip->midi != nullptr || clip->audio->stretch_mode == engine::StretchMode::slices);
}

std::string BrowserModel::put_groove(const engine::Groove& groove, const Place& place)
{
    engine::Project& project = session_.project();
    return session_.editor().edit("Change Groove", [&]() -> std::string {
        std::vector<engine::ClipId> clips = clips_at(place);
        if (clips.empty()) {
            return "There is no clip here.";
        }
        std::erase_if(clips, [this](engine::ClipId clip) { return !has_grooves(clip); });
        if (clips.empty()) {
            return no_slices;
        }
        const engine::GrooveId id = project.add_groove(groove);
        for (const engine::ClipId clip : clips) {
            engine::GrooveUse use =
                project.find_clip(clip)->basics().groove.value_or(engine::GrooveUse{});
            use.groove = id;
            project.set_clip_groove(clip, use);
        }
        return {};
    });
}

std::string BrowserModel::add_to_chain(const Item& item)
{
    ChainModel& chain = models_.chain;
    const auto view = chain.view();
    if (!view.shown) {
        return "Select a track first, for its Chain.";
    }
    const ChainModel::Target& target = view.target;
    if (const auto* const device = std::get_if<OwnDevice>(&item.what)) {
        switch (device->kind) {
        case OwnDevice::Kind::effect: return chain.add_effect(target, device->effect);
        case OwnDevice::Kind::effect_stack: return chain.add_effect_stack(target);
        case OwnDevice::Kind::instrument_stack: return chain.add_instrument_stack(target);
        case OwnDevice::Kind::hardware_instrument: return chain.choose_hardware_instrument(target);
        case OwnDevice::Kind::cv_level: return chain.add_cv_level_device(target);
        case OwnDevice::Kind::clock: return chain.add_clock_device(target);
        }
        return {};
    }
    if (const auto* const plugin = std::get_if<Plugin>(&item.what)) {
        const PluginChoice choice{.format = plugin->info.format, .id = plugin->info.id,
                                  .name = plugin->info.name, .vendor = plugin->info.vendor};
        return engine::is_instrument(plugin->info) ? chain.choose_instrument(target, choice)
                                                   : chain.add_effect(target, choice);
    }
    const Preset& preset = std::get<Preset>(item.what);
    switch (preset.from) {
    case Preset::From::evenflow: return models_.presets.add_built_in(target, preset.kind, preset.name);
    case Preset::From::user: return models_.presets.add(target, preset.kind, preset.name);
    case Preset::From::plugin:
        if (const engine::PluginInfo* const plugin = plugin_for(preset)) {
            return models_.presets.add(target, *plugin, *preset.own);
        }
        return "Its plugin is not there.";
    }
    return {};
}

std::string BrowserModel::put(const Item& item, const Place& place)
{
    if (std::string no = refused(item, place); !no.empty()) {
        return no;
    }
    using At = Place::Kind;
    if (const auto* const sound = std::get_if<Sound>(&item.what)) {
        if (place.kind == At::timeline) {
            return timeline_.import({sound->file}, grid_.track_id(place.track), place.at);
        }
        if (place.kind == At::slot) {
            std::string said = grid_.import_file(place.track, place.scene, sound->file);
            if (said.empty()) {
                grid_.select_slot(place.track, place.scene);
            }
            return said;
        }
        // A new track with it, as one undo step.
        const Gesture both = Gesture::start();
        engine::TrackId made{};
        std::string said = session_.editor().edit("Import File", [&] {
            made = sound->midi ? session_.project().add_midi_track(item.name)
                               : session_.project().add_audio_track(item.name);
        }, both);
        if (!said.empty()) {
            return said;
        }
        const std::size_t track = grid_.track_position(made).value();
        said = grid_.import_file(track, place.scene, sound->file, both);
        if (!said.empty()) {
            (void)session_.undo(); // no track without its sound
            return said;
        }
        grid_.select_slot(track, place.scene);
        return {};
    }
    if (goes_in_chain(item)) {
        if (place.kind != At::chain) {
            grid_.pick_track(place.track);
        }
        return add_to_chain(item);
    }
    if (std::holds_alternative<Scale>(item.what)) {
        return models_.tunings.choose(session_.project().tracks().at(place.track).id, item.name);
    }
    return put_groove(std::get<GroovesModel::Choice>(item.what).groove, place);
}

BrowserModel::Place BrowserModel::place_for(const Item& item, bool on_timeline) const
{
    using At = Place::Kind;
    const GridModel::Selection selected = grid_.selection();
    if (goes_in_chain(item)) {
        return {.kind = At::chain};
    }
    const bool in_slot = selected.kind == Kind::clip || selected.kind == Kind::empty_slot;
    const Place slot{.kind = At::slot, .track = selected.track, .scene = selected.scene};
    if (std::holds_alternative<Sound>(item.what)) {
        if (on_timeline) {
            const bool there = in_slot || selected.kind == Kind::track;
            return {.kind = grid_.track_count() == 0 ? At::free : At::timeline,
                    .track = there ? selected.track : 0,
                    .at = models_.engine.transport().state().tick};
        }
        return in_slot && refused(item, slot).empty()
                   ? slot
                   : Place{.kind = At::free, .scene = in_slot ? selected.scene : 0};
    }
    if (in_slot) {
        return slot;
    }
    if (const auto clip = grid_.selected_clip()) {
        if (const auto found = session_.project().find_clip(*clip);
            found && found->timeline != nullptr) {
            return {.kind = At::timeline, .track = grid_.track_position(found->track).value_or(0),
                    .at = found->timeline->position};
        }
    }
    return selected.kind == Kind::track ? Place{.kind = At::track, .track = selected.track}
                                        : Place{};
}

std::optional<Found> BrowserModel::next_use(const Item& item)
{
    const auto* const media = std::get_if<Media>(&item.what);
    if (media == nullptr || media->uses.empty()) {
        return std::nullopt;
    }
    next_ = item.name == gone_to_ ? next_ + 1 : 0;
    gone_to_ = item.name;
    return media->uses[next_ % media->uses.size()];
}

// ---- Swap ---------------------------------------------------------------------------------

std::optional<BrowserModel::Swap> BrowserModel::what_to_swap() const
{
    Swap swap;
    if (section_ == Section::presets) {
        const auto view = models_.chain.view();
        engine::DeviceId device{};
        if (view.shown && view.selected.size() == 1) {
            device = view.selected.front();
        } else if (view.shown && view.selected.empty() && view.instrument) {
            device = view.instrument_device; // a track with nothing else selected
        } else {
            return std::nullopt;
        }
        swap.device = models_.presets.of(device);
        swap.kind = models_.presets.kind_of(*swap.device);
        return swap.kind.empty() ? std::nullopt : std::optional(std::move(swap));
    }
    if (section_ == Section::sounds) {
        const GridModel::Selection selected = grid_.selection();
        if (selected.kind == Kind::clip) {
            swap.slot = Place{.kind = Place::Kind::slot, .track = selected.track,
                              .scene = selected.scene};
            return swap;
        }
        if (const auto clip = grid_.selected_clip()) {
            swap.clip = *clip;
            return swap;
        }
    }
    return std::nullopt;
}

std::string BrowserModel::swap_refused() const
{
    if (section_ != Section::sounds && section_ != Section::presets) {
        return "Sounds and presets are swapped.";
    }
    return what_to_swap() ? std::string()
           : section_ == Section::sounds ? "Select a clip first, to swap its sound."
                                         : "Select a Device first, to swap its preset.";
}

void BrowserModel::start_swap()
{
    swap_ = what_to_swap();
    if (swap_) {
        swap_->gesture = Gesture::start();
        find();
    }
}

void BrowserModel::end_swap()
{
    if (std::exchange(swap_, std::nullopt)) {
        find();
    }
}

std::string BrowserModel::try_item(const Item& item)
{
    if (!swap_) {
        return {};
    }
    if (const auto* const preset = std::get_if<Preset>(&item.what); preset && swap_->device) {
        switch (preset->from) {
        case Preset::From::evenflow:
            return models_.presets.load_built_in(*swap_->device, preset->name, swap_->gesture);
        case Preset::From::user:
            return models_.presets.load(*swap_->device, preset->name, swap_->gesture);
        case Preset::From::plugin:
            return models_.presets.load(*swap_->device, *preset->own, swap_->gesture);
        }
    }
    const auto* const sound = std::get_if<Sound>(&item.what);
    if (sound == nullptr) {
        return {};
    }
    if (swap_->slot) {
        if (std::string no = refused(item, *swap_->slot); !no.empty()) {
            return no;
        }
        std::string said =
            grid_.import_file(swap_->slot->track, swap_->slot->scene, sound->file, swap_->gesture);
        if (said.empty()) {
            grid_.select_slot(swap_->slot->track, swap_->slot->scene);
        }
        return said;
    }
    std::string said = timeline_.replace(swap_->clip, sound->file, swap_->gesture);
    if (said.empty()) {
        swap_->clip = grid_.selected_clip().value_or(swap_->clip);
    }
    return said;
}

} // namespace evenflow::app
