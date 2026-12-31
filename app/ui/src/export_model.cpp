// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/export_model.hpp>

#include "settings_text.hpp"

#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <sstream>
#include <system_error>
#include <variant>

namespace evenflow::app {
namespace {

using What = ExportChoices::What;
using Range = ExportChoices::Range;
using engine::AudioFileKind;

constexpr SettingsFormat file_format{"evenflow-export", 1, "export settings"};

constexpr std::array<std::pair<What, std::string_view>, 3> whats{
    {{What::main, "main"}, {What::all_tracks, "all"}, {What::chosen_tracks, "chosen"}}};
constexpr std::array<std::pair<Range, std::string_view>, 3> ranges{
    {{Range::whole, "whole"}, {Range::loop, "loop"}, {Range::selection, "selection"}}};
constexpr std::array<std::pair<AudioFileKind, std::string_view>, 3> kinds{
    {{AudioFileKind::wav, "wav"}, {AudioFileKind::aiff, "aiff"}, {AudioFileKind::flac, "flac"}}};
constexpr std::array<int, 6> rates{44'100, 48'000, 88'200, 96'000, 176'400, 192'000};

template <typename Value, std::size_t count>
std::string_view word_of(const std::array<std::pair<Value, std::string_view>, count>& words,
                         Value value)
{
    return std::ranges::find(words, value, &std::pair<Value, std::string_view>::first)->second;
}

template <typename Value, std::size_t count>
void take(const std::array<std::pair<Value, std::string_view>, count>& words,
          std::string_view word, Value& value)
{
    const auto found =
        std::ranges::find(words, word, &std::pair<Value, std::string_view>::second);
    if (found != words.end()) {
        value = found->first;
    }
}

std::string_view extension_of(AudioFileKind kind)
{
    return kind == AudioFileKind::aiff ? ".aiff" : kind == AudioFileKind::flac ? ".flac" : ".wav";
}

// Whether a track has sound of its own to write: a MIDI Track without an Instrument has none, and
// one whose Instrument is hardware has none unless the export is in real time.
bool makes_sound(const engine::Track& track, bool in_real_time)
{
    if (track.kind != engine::TrackKind::midi) {
        return true;
    }
    bool found = false;
    engine::for_each_device(track.devices, [&](const engine::Device& device) {
        found = found || (in_real_time && engine::sounds_through_hardware(device));
        const auto* const plugin = std::get_if<engine::PluginDevice>(&device);
        found = found || (plugin != nullptr && plugin->role == engine::PluginRole::instrument);
    });
    return found;
}

// Whether it plays a synthesizer or a modular.
bool plays_hardware(const engine::Track& track)
{
    bool found = track.midi_output && !track.midi_output->track && !track.midi_output->port.empty();
    engine::for_each_device(track.devices, [&found](const engine::Device& device) {
        const auto* const effect = std::get_if<engine::EffectDevice>(&device);
        found = found || std::holds_alternative<engine::PitchGateDevice>(device)
                || (effect != nullptr && effect->cables.midi_port);
    });
    return found;
}

// "Bass", "Bass and Acid", "Bass, Acid and Lead".
std::string listed(const std::vector<std::string>& names)
{
    std::string text;
    for (std::size_t n = 0; n < names.size(); ++n) {
        text += (n == 0 ? "" : n + 1 == names.size() ? " and " : ", ") + names[n];
    }
    return text;
}

} // namespace

std::string to_text(const ExportChoices& choices)
{
    const auto yes = [](bool on) { return on ? "true" : "false"; };
    std::ostringstream out;
    out << settings_header(file_format);
    out << "what\t" << word_of(whats, choices.what) << '\n';
    out << "range\t" << word_of(ranges, choices.range) << '\n';
    out << "format\t" << word_of(kinds, choices.kind) << '\n';
    out << "bits\t" << choices.bits << '\n';
    out << "sample_rate\t" << choices.sample_rate << '\n';
    out << "dither\t" << yes(choices.dither) << '\n';
    out << "tail\t" << yes(choices.tail) << '\n';
    out << "tail_seconds\t" << choices.tail_seconds << '\n';
    out << "as_loop\t" << yes(choices.as_loop) << '\n';
    out << "inside_groups\t" << yes(choices.inside_groups) << '\n';
    out << "at_places\t" << yes(choices.at_places) << '\n';
    out << "in_real_time\t" << yes(choices.in_real_time) << '\n';
    out << "live_tail_seconds\t" << choices.live_tail_seconds << '\n';
    out << "folder\t" << escape(engine::utf8(choices.folder)) << '\n';
    return out.str();
}

std::optional<ExportChoices> export_choices_from_text(std::string_view text)
{
    const auto lines = read_settings_lines(text, file_format, nullptr);
    if (!lines) {
        return std::nullopt;
    }
    ExportChoices choices;
    for (const SettingsLine& fields : *lines) {
        if (fields.size() != 2) {
            continue;
        }
        const std::string_view key = fields[0];
        const std::string_view word = fields[1];
        const auto on = [word](bool& value) {
            if (word == "true" || word == "false") {
                value = word == "true";
            }
        };
        int number = 0;
        if (key == "what") {
            take(whats, word, choices.what);
        } else if (key == "range") {
            take(ranges, word, choices.range);
        } else if (key == "format") {
            take(kinds, word, choices.kind);
        } else if (key == "bits" && whole_int(word, number)
                   && (number == 16 || number == 24 || number == 32)) {
            choices.bits = number;
        } else if (key == "sample_rate" && whole_int(word, number)
                   && (number == 0 || std::ranges::find(rates, number) != rates.end())) {
            choices.sample_rate = static_cast<std::uint32_t>(number);
        } else if (key == "dither") {
            on(choices.dither);
        } else if (key == "tail") {
            on(choices.tail);
        } else if (key == "tail_seconds" && whole_int(word, number) && number >= 1
                   && number <= ExportChoices::max_tail_seconds) {
            choices.tail_seconds = number;
        } else if (key == "in_real_time") {
            on(choices.in_real_time);
        } else if (key == "live_tail_seconds" && whole_int(word, number) && number >= 1
                   && number <= ExportChoices::max_tail_seconds) {
            choices.live_tail_seconds = number;
        } else if (key == "as_loop") {
            on(choices.as_loop);
        } else if (key == "inside_groups") {
            on(choices.inside_groups);
        } else if (key == "at_places") {
            on(choices.at_places);
        } else if (key == "folder") {
            choices.folder = engine::path_from_utf8(unescape(word));
        }
    }
    if (choices.kind == AudioFileKind::flac && choices.bits == 32) {
        choices.bits = 24;
    }
    return choices;
}

ExportModel::ExportModel(ProjectSession& session, engine::Engine& engine,
                         std::filesystem::path settings_file)
    : session_(session), engine_(engine), settings_file_(std::move(settings_file))
{
    if (!settings_file_.empty()) {
        if (const auto text = load_settings_text(settings_file_, nullptr)) {
            choices_ = export_choices_from_text(*text).value_or(ExportChoices{});
        }
    }
}

ExportModel::~ExportModel()
{
    if (export_ != nullptr) {
        export_.reset();
        give_back();
    }
}

void ExportModel::begin(Selected selected)
{
    selected_ = std::move(selected);
    result_.reset();
}

void ExportModel::choose(ExportChoices choices)
{
    if (choices.kind == AudioFileKind::flac && choices.bits == 32) {
        choices.bits = 24;
    }
    if (choices.bits != choices_.bits) {
        choices.dither = choices.bits == 16;
    }
    for (int* const seconds : {&choices.tail_seconds, &choices.live_tail_seconds}) {
        *seconds = std::clamp(*seconds, 1, ExportChoices::max_tail_seconds);
    }
    choices_ = std::move(choices);
}

std::vector<ExportModel::TrackChoice> ExportModel::tracks() const
{
    std::vector<TrackChoice> found;
    const bool live = in_real_time();
    for (const engine::Track& track : session_.project().tracks()) {
        if (makes_sound(track, live)) {
            found.push_back({track.id, track.name,
                             std::ranges::find(selected_.tracks, track.id)
                                 != selected_.tracks.end()});
        }
    }
    return found;
}

void ExportModel::choose(engine::TrackId track, bool chosen)
{
    std::erase(selected_.tracks, track);
    if (chosen) {
        selected_.tracks.push_back(track);
    }
}

std::uint32_t ExportModel::device_rate() const
{
    return engine_.prepared() ? engine_.device_rate() : 48'000;
}

std::vector<std::string> ExportModel::from_hardware() const
{
    const engine::Project& project = session_.project();
    std::vector<std::string> names;
    for (const engine::TrackId track : engine::tracks_from_hardware(
             project, engine_.connections().hardware_inputs, engine_.connections().outboards)) {
        names.push_back(track == engine::main_track ? std::string("Main")
                                                    : project.track(track).name);
    }
    return names;
}

bool ExportModel::offers_real_time() const
{
    return engine_.device_setup().format.sample_rate > 0.0 && !from_hardware().empty();
}

bool ExportModel::in_real_time() const
{
    return choices_.in_real_time && offers_real_time();
}

std::uint32_t ExportModel::sample_rate() const
{
    return choices_.sample_rate != 0 && !in_real_time() ? choices_.sample_rate : device_rate();
}

std::optional<std::pair<engine::Tick, engine::Tick>> ExportModel::range() const
{
    const engine::Project& project = session_.project();
    switch (choices_.range) {
    case Range::loop:
        return std::pair{project.loop_range().start, project.loop_range().end};
    case Range::selection:
        return selected_.time;
    case Range::whole:
        break;
    }
    engine::Tick end = 0;
    for (const engine::Track& track : project.tracks()) {
        if (!track.timeline.empty()) {
            end = std::max(end, track.timeline.back().end(project.tempo_map()));
        }
    }
    return end > 0 ? std::optional(std::pair{engine::Tick{0}, end}) : std::nullopt;
}

double ExportModel::seconds() const
{
    const auto part = range();
    return part ? seconds_of(part->first, part->second) : 0.0;
}

double ExportModel::seconds_of(engine::Tick from, engine::Tick to) const
{
    const engine::TempoMap& song = session_.project().tempo_map();
    return song.seconds_at(static_cast<double>(to)) - song.seconds_at(static_cast<double>(from));
}

bool ExportModel::offers_places() const
{
    const auto part = range();
    return part && std::ranges::any_of(session_.project().places(), [&](const engine::Place& place) {
               return place.at > part->first && place.at < part->second;
           });
}

std::vector<ExportModel::Stretch> ExportModel::stretches() const
{
    const auto part = range();
    if (!part) {
        return {};
    }
    std::vector<Stretch> found{{.from = part->first, .to = part->second}};
    if (!choices_.at_places || !offers_places()) {
        return found;
    }
    found.front().name = "Start";
    std::size_t number = 0;
    for (const engine::Place& place : session_.project().places()) {
        ++number;
        if (place.at >= part->second) {
            break;
        }
        const std::string name =
            place.name.empty() ? "Place " + std::to_string(number) : place.name;
        if (place.at <= part->first) {
            found.front().name = name; // the range begins within it
            continue;
        }
        found.back().to = place.at;
        found.push_back({.from = place.at, .to = part->second, .name = name});
    }
    return found;
}

std::vector<ExportModel::File> ExportModel::files() const
{
    const engine::Project& project = session_.project();
    std::vector<File> found;
    if (choices_.what == What::main) {
        found.push_back({.name = "Main"});
    } else {
        const std::vector<engine::TrackId> all =
            engine::tracks_to_export(project, choices_.inside_groups);
        for (const TrackChoice& track : tracks()) {
            if (choices_.what == What::chosen_tracks
                    ? track.chosen
                    : std::ranges::find(all, track.id) != all.end()) {
                found.push_back({.name = track.name, .track = track.id});
            }
        }
    }
    const std::vector<Stretch> parts = stretches();
    if (parts.size() > 1) {
        // Numbered, that they stand in the order of the music.
        std::vector<File> each;
        const std::size_t digits = std::to_string(parts.size()).size();
        for (std::size_t n = 0; n < parts.size(); ++n) {
            std::string number = std::to_string(n + 1);
            number.insert(0, digits - number.size(), '0');
            for (const File& file : found) {
                each.push_back({.name = number + " " + parts[n].name + " " + file.name,
                                .track = file.track,
                                .stretch = n});
            }
        }
        found = std::move(each);
    }
    const std::uint32_t rate = sample_rate();
    const auto bytes_of = [&](const Stretch& part) {
        return static_cast<std::uint64_t>(std::ceil(seconds_of(part.from, part.to) * rate))
               * static_cast<std::uint64_t>(choices_.bits / 8 * 2);
    };
    // Two names that differ in case only are one file on some systems.
    std::set<std::string> taken;
    for (File& file : found) {
        const std::string base = engine::as_file_name(session_.title() + " " + file.name);
        std::string name = base;
        const auto lower = [](std::string text) {
            std::ranges::transform(text, text.begin(), [](char each) {
                return each >= 'A' && each <= 'Z' ? static_cast<char>(each - 'A' + 'a') : each;
            });
            return text;
        };
        for (int n = 2; !taken.insert(lower(name)).second; ++n) {
            name = base + " " + std::to_string(n);
        }
        file.name = name + std::string(extension_of(choices_.kind));
        file.bytes = file.stretch < parts.size() ? bytes_of(parts[file.stretch]) : 0;
        std::error_code ignored;
        file.replaces = !choices_.folder.empty()
                        && std::filesystem::exists(
                            choices_.folder / engine::path_from_utf8(file.name), ignored);
    }
    return found;
}

std::vector<std::string> ExportModel::warnings() const
{
    const engine::Project& project = session_.project();
    std::vector<std::string> found;
    std::vector<std::string> hardware;
    std::map<engine::ClipId, std::string> placed; // the track of each clip on the Timeline
    std::map<engine::DeviceId, std::string> plugins;
    const bool live = in_real_time();
    for (const engine::Track& track : project.tracks()) {
        for (const engine::TimelineClip& clip : track.timeline) {
            placed.emplace(clip.id(), track.name);
        }
        if (!track.timeline.empty() && !makes_sound(track, live) && plays_hardware(track)) {
            hardware.push_back(track.name);
        }
        engine::for_each_device(track.devices, [&](const engine::Device& device) {
            if (const auto* const plugin = std::get_if<engine::PluginDevice>(&device)) {
                plugins.emplace(plugin->id, track.name + ": " + plugin->name);
            }
        });
    }
    if (!hardware.empty()) {
        found.push_back(listed(hardware)
                        + (hardware.size() == 1 ? " plays only hardware: it is not in the files."
                                                : " play only hardware: they are not in the files."));
    }
    if (!live) {
        std::vector<std::string> through = from_hardware();
        std::erase_if(through, [&hardware](const std::string& name) {
            return std::ranges::find(hardware, name) != hardware.end();
        });
        if (!through.empty()) {
            found.push_back(listed(through) + (through.size() == 1 ? " has" : " have")
                            + " sound from hardware, which is not in the files.");
        }
    }
    for (const engine::OfflineMedia& missing : project.offline_media()) {
        std::set<std::string> on;
        for (const engine::ClipId clip : missing.clips) {
            if (const auto track = placed.find(clip); track != placed.end()) {
                on.insert(track->second);
            }
        }
        if (!on.empty()) {
            found.push_back(listed({on.begin(), on.end()}) + ": \""
                            + engine::utf8(missing.file.filename())
                            + "\" is missing. It will be silent.");
        }
    }
    const auto name_all = [&](const std::vector<engine::DeviceId>& devices, const char* what) {
        for (const engine::DeviceId device : devices) {
            if (const auto plugin = plugins.find(device); plugin != plugins.end()) {
                found.push_back(plugin->second + what);
            }
        }
    };
    name_all(engine_.plugins().missing(), " is missing. What it does will not be heard.");
    // The export loads it anew, so it may well play.
    name_all(engine_.plugins().crashed(), " has crashed, and may do so again.");
    return found;
}

std::string ExportModel::refusal() const
{
    if (const auto part = range(); !part) {
        return choices_.range == Range::selection ? "No time is selected on the Timeline."
                                                  : "There is nothing on the Timeline.";
    }
    if (choices_.as_loop && !std::ranges::all_of(stretches(), [](const Stretch& part) {
            return engine::LoopRange{part.from, part.to}.valid();
        })) {
        return "A loop is at least a 1/16 note long.";
    }
    if (files().empty()) {
        return "No track is chosen.";
    }
    if (choices_.folder.empty()) {
        return "Choose a folder for the files.";
    }
    return {};
}

std::string ExportModel::start()
{
    if (running()) {
        return "An export runs already.";
    }
    if (std::string why = refusal(); !why.empty()) {
        return why;
    }
    std::error_code error;
    std::filesystem::create_directories(choices_.folder, error);
    if (error) {
        return "The folder could not be made: " + error.message() + ".";
    }
    if (!settings_file_.empty()) {
        (void)save_settings_text(settings_file_, to_text(choices_), nullptr);
    }
    session_.finish_recordings(); // what it wrote is to be in the files
    writing_ = files();
    parts_ = stretches();
    part_ = 0;
    before_ = 0.0;
    spoilt_.clear();
    written_.clear();
    length_ = seconds();
    result_.reset();
    began_ = std::chrono::steady_clock::now();
    live_ = in_real_time();
    if (live_) {
        stood_at_ = engine_.transport().state().tick;
        engine_.set_stops_at_places(false);
        (void)engine_.stop_all();
    }
    begin_stretch();
    if (!live_) {
        engine_.set_resting(true);
    }
    return {};
}

void ExportModel::begin_stretch()
{
    const Stretch& part = parts_[part_];
    engine::ExportSettings settings{
        .files = {},
        .from = part.from,
        .to = part.to,
        .as_loop = choices_.as_loop,
        .format = {choices_.kind, choices_.bits, choices_.dither && choices_.bits != 32},
        .sample_rate = sample_rate(),
        .block_frames = engine_.device_block_frames(),
        .render_threads = engine_.render_threads(),
        .hardware = engine_.connections().hardware_outputs,
        .hosting = engine_.plugins().hosting()};
    if (choices_.tail && !choices_.as_loop) {
        settings.tail = in_real_time() ? choices_.live_tail_seconds : choices_.tail_seconds;
    }
    for (const File& file : writing_) {
        if (file.stretch == part_) {
            settings.files.push_back(
                {choices_.folder / engine::path_from_utf8(file.name), file.track});
        }
    }
    for (const engine::Track& track : session_.project().tracks()) {
        engine::for_each_device(track.devices, [&](const engine::Device& device) {
            if (const auto* const plugin = std::get_if<engine::PluginDevice>(&device)) {
                settings.plugin_states.emplace(plugin->id,
                                               engine_.plugins().states_to_copy(plugin->id));
            }
        });
    }
    if (live_) {
        // It stands still where the range begins (EXP-18).
        settings.on_device = &engine_;
        (void)engine_.transport().stop();
        (void)engine_.transport().locate(part.from);
    }
    export_ = std::make_unique<engine::TimelineExport>(session_.project(), std::move(settings));
}

void ExportModel::cancel() noexcept
{
    if (export_ != nullptr) {
        export_->cancel();
    }
}

bool ExportModel::poll()
{
    if (export_ != nullptr && part_ == 0
        && export_->state() == engine::TimelineExport::State::loading) {
        began_ = std::chrono::steady_clock::now(); // what it renders is timed
    }
    if (export_ == nullptr || export_->running()) {
        return false;
    }
    Result result{.state = export_->state(), .folder = choices_.folder};
    if (result.state == engine::TimelineExport::State::failed) {
        result.failure = export_->failure();
    } else if (result.state == engine::TimelineExport::State::done) {
        std::size_t of_part = 0;
        for (const File& file : writing_) {
            if (file.stretch != part_) {
                continue;
            }
            const auto& written = export_->written()[of_part++];
            std::error_code ignored;
            const auto size = std::filesystem::file_size(
                choices_.folder / engine::path_from_utf8(file.name), ignored);
            written_.push_back(
                {.name = file.name,
                 .bytes = ignored ? 0 : size,
                 .clipped = written.clipped,
                 .over_db = written.clipped == 0
                                ? 0.0
                                : 20.0 * std::log10(static_cast<double>(written.peak))});
        }
    }
    const auto& spoilt = export_->spoilt();
    spoilt_.insert(spoilt_.end(), spoilt.begin(), spoilt.end());
    if (result.state == engine::TimelineExport::State::done && part_ + 1 < parts_.size()) {
        before_ += seconds_of(parts_[part_].from, parts_[part_].to);
        ++part_;
        export_.reset(); // its files are closed
        begin_stretch();
        return false;
    }
    result.files = std::move(written_); // whole ones, also where a later one failed
    result.spoilt = spoilt_bars(spoilt_);
    result_ = std::move(result);
    export_.reset();
    give_back();
    return true;
}

void ExportModel::give_back()
{
    if (live_) {
        (void)engine_.transport().locate(stood_at_);
        engine_.set_stops_at_places(true);
    } else {
        engine_.set_resting(false);
    }
}

std::vector<std::string>
ExportModel::spoilt_bars(const std::vector<engine::TimelineExport::Spoilt>& spoilt) const
{
    using By = engine::TimelineExport::Spoilt::By;
    std::vector<std::string> told;
    for (const By by : {By::dropout, By::slow_disk}) {
        std::set<std::int64_t> bars;
        for (const auto& each : spoilt) {
            if (each.by == by) {
                const engine::TempoMap& song = session_.project().tempo_map();
                bars.insert(engine::bar_beat_tick(each.at, song.meter_at(each.at)).bar);
            }
        }
        if (bars.empty()) {
            continue;
        }
        std::vector<std::string> names;
        for (const std::int64_t bar : bars) {
            names.push_back(std::to_string(bar));
        }
        told.push_back((by == By::dropout ? "The sound was interrupted in "
                                          : "Sound came too late from the disk in ")
                       + std::string(names.size() == 1 ? "bar " : "bars ") + listed(names) + ".");
    }
    return told;
}

ExportModel::Progress ExportModel::progress() const
{
    Progress now;
    if (export_ == nullptr) {
        return now;
    }
    now.in_real_time = live_;
    now.loading = part_ == 0 && export_->state() == engine::TimelineExport::State::loading;
    if (now.loading) {
        return now;
    }
    const double here = seconds_of(parts_[part_].from, parts_[part_].to);
    now.done = length_ > 0.0 ? (before_ + export_->progress() * here) / length_ : 0.0;
    const double taken = std::chrono::duration<double>(std::chrono::steady_clock::now() - began_).count();
    if (taken > 0.5 && now.done > 0.0) {
        now.speed = now.done * length_ / taken;
        now.seconds_left = taken * (1.0 - now.done) / now.done;
    }
    return now;
}

} // namespace evenflow::app
