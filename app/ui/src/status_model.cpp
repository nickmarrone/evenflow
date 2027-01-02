// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/status_model.hpp>
#include <evenflow/app/find.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace evenflow::app {

namespace {

// Whether a problem belongs to the open Project, and not to the app, whose
// problems last whichever Project is open.
bool about_the_project(engine::ProblemKind kind)
{
    switch (kind) {
    case engine::ProblemKind::test:
    case engine::ProblemKind::lost_sync:
    case engine::ProblemKind::audio_device:
    case engine::ProblemKind::plugin_scan:
    case engine::ProblemKind::dropouts:
    case engine::ProblemKind::recording:
    case engine::ProblemKind::recording_disk:
    case engine::ProblemKind::preferences:
        return false;
    case engine::ProblemKind::missing_media:
    case engine::ProblemKind::missing_hardware:
    case engine::ProblemKind::missing_plugin:
    case engine::ProblemKind::sandbox_crash:
    case engine::ProblemKind::sandbox_late:
    case engine::ProblemKind::cv_clipping:
    case engine::ProblemKind::autosave:
    case engine::ProblemKind::project_file:
    case engine::ProblemKind::plugin_state:
    case engine::ProblemKind::recording_found:
    case engine::ProblemKind::unexpressed:
    case engine::ProblemKind::untuned:
    case engine::ProblemKind::broken_device:
    case engine::ProblemKind::broken_loop:
    case engine::ProblemKind::slow_disk:
        return true;
    }
    return true;
}

// The track a Problem names by number; null if it is gone by now.
const engine::Track* find_track(const engine::Project& project, std::int64_t number)
{
    const auto found = std::ranges::find_if(project.tracks(), [number](const engine::Track& track) {
        return static_cast<std::int64_t>(track.id) == number;
    });
    return found != project.tracks().end() ? &*found : nullptr;
}

// What a Device that makes or changes sound is called; empty for any other.
std::string sounding_name(const engine::Track& track, engine::DeviceId device)
{
    const engine::Device* const found = track.device(device);
    const bool sounds = found != nullptr
                        && (std::holds_alternative<engine::PluginDevice>(*found)
                            || std::holds_alternative<engine::EffectDevice>(*found));
    return sounds ? device_name(*found) : std::string();
}

} // namespace

std::string StatusModel::describe(const engine::Problem& problem)
{
    const std::string subject = std::to_string(problem.subject);
    switch (problem.kind) {
    case engine::ProblemKind::test:
        return "Test problem: the status bar is working";
    case engine::ProblemKind::missing_media:
        return "A clip's file is missing (clip " + subject + ")";
    case engine::ProblemKind::missing_hardware:
        return "A port or an input is missing (device " + subject + ")";
    case engine::ProblemKind::missing_plugin:
        return "A plugin is not installed (plugin " + subject + ")";
    case engine::ProblemKind::sandbox_crash:
        return "A plugin crashed: it is silent until it is reloaded (plugin " + subject + ")";
    case engine::ProblemKind::sandbox_late:
        return "The plugin sandbox was too slow: its plugins played silence";
    case engine::ProblemKind::lost_sync:
        return "The MIDI clock stopped coming: playing on at its last tempo";
    case engine::ProblemKind::cv_clipping:
        return "A Hardware CV out is clipping (output " + subject + ")";
    case engine::ProblemKind::audio_device:
        return "The audio device is not working";
    case engine::ProblemKind::autosave:
        return "Could not autosave the Project";
    case engine::ProblemKind::project_file:
        return "The Project could not be saved or opened";
    case engine::ProblemKind::plugin_scan:
        return "The scan for plugins found trouble";
    case engine::ProblemKind::plugin_state:
        if (problem.detail == 1) {
            return "A plugin's state could not be saved; the earlier state was kept (plugin "
                   + subject + ")";
        }
        return "A plugin's saved state could not be loaded; it starts with its defaults (plugin "
               + subject + ")";
    case engine::ProblemKind::preferences:
        return "The preferences could not be read or saved";
    case engine::ProblemKind::broken_device:
        return "A Device put out a broken signal: it was silenced and reset (device " + subject
               + ")";
    case engine::ProblemKind::broken_loop:
        return "A loop of Sends grew without end: it was silenced and reset (track " + subject
               + ")";
    case engine::ProblemKind::dropouts:
        return "The sound dropped out";
    case engine::ProblemKind::slow_disk:
        return "Disk too slow: the sound of track " + subject + " did not come in time";
    case engine::ProblemKind::recording:
        return "A recording ended by itself";
    case engine::ProblemKind::recording_found:
        return "A crash left recordings that this Project does not have";
    case engine::ProblemKind::unexpressed:
        return "An Instrument takes no expression of single notes";
    case engine::ProblemKind::untuned:
        return "An Instrument takes no tunings";
    case engine::ProblemKind::recording_disk:
        return "There is little room on the disk for a recording";
    }
    return "Unknown problem";
}

std::string StatusModel::describe(const engine::Problem& problem, const engine::Project& project)
{
    if (problem.kind == engine::ProblemKind::slow_disk) {
        if (const engine::Track* const track = find_track(project, problem.subject)) {
            return "Disk too slow: a clip on " + track->name
                   + " was silent until its sound had come";
        }
    }
    if (problem.kind == engine::ProblemKind::broken_device) {
        const engine::DeviceId device{problem.subject};
        const engine::Track* const track = project.track_with(device);
        const std::string name = track != nullptr ? sounding_name(*track, device) : std::string{};
        if (!name.empty()) {
            return name + " on " + track->name
                   + " put out a broken signal: it was silenced and reset";
        }
    }
    if (problem.kind == engine::ProblemKind::broken_loop) {
        const engine::Track* const from = find_track(project, problem.subject);
        const engine::Track* const back_to = find_track(project, problem.detail);
        if (from != nullptr && back_to != nullptr) {
            const std::string sends =
                from == back_to ? "The Send from " + from->name + " to itself"
                                : "The loop of Sends from " + from->name + " back to "
                                      + back_to->name;
            return sends + " grew without end: it was silenced and reset";
        }
    }
    return describe(problem);
}

void StatusModel::report(const engine::Problem& problem)
{
    report(problem, describe(problem));
}

void StatusModel::report(const engine::Problem& problem, std::string message)
{
    const auto same = std::ranges::find_if(entries_, [&](const Entry& entry) {
        return entry.problem.kind == problem.kind && entry.problem.subject == problem.subject;
    });
    if (same != entries_.end()) {
        ++revision_;
        ++same->count;
        same->problem = problem;
        same->last = ++reports_;
        same->message = std::move(message);
        return;
    }
    ++revision_;
    entries_.push_back({next_id_++, problem, std::move(message), 1, ++reports_});
}

std::size_t StatusModel::drain(engine::Engine& engine, const engine::Project& project)
{
    std::size_t taken = 0;
    while (const auto problem = engine.pop_problem()) {
        report(*problem, describe(*problem, project));
        ++taken;
    }
    return taken;
}

bool StatusModel::drop_found_plugins(const engine::PluginHost& host)
{
    const auto missing_kind = [](const Entry& entry) {
        return entry.problem.kind == engine::ProblemKind::missing_plugin;
    };
    if (std::ranges::none_of(entries_, missing_kind)) {
        return false;
    }
    const std::vector<engine::DeviceId> missing = host.missing();
    return drop([&](const Entry& entry) {
        return missing_kind(entry)
               && std::ranges::none_of(missing, [&](engine::DeviceId device) {
                      // As the engine names it in a Problem.
                      return static_cast<std::uint32_t>(device) == entry.problem.subject;
                  });
    });
}

bool StatusModel::drop_regained_clock(const engine::TransportState& transport)
{
    return !transport.clock_lost && drop([](const Entry& entry) {
        return entry.problem.kind == engine::ProblemKind::lost_sync;
    });
}

bool StatusModel::sync_plugin_state(const engine::PluginHost& host)
{
    bool changed = false;
    const std::vector<engine::DeviceId> refused = host.state_refused();
    // Devices that are not refused any more, or are gone.
    std::erase_if(state_refused_seen_, [&](engine::DeviceId device) {
        return std::ranges::find(refused, device) == refused.end();
    });
    changed |= drop([&](const Entry& entry) {
        return entry.problem.kind == engine::ProblemKind::plugin_state && entry.problem.detail == 0
               && std::ranges::none_of(refused, [&](engine::DeviceId device) {
                      return static_cast<std::uint32_t>(device) == entry.problem.subject;
                  });
    });
    for (const engine::DeviceId device : refused) {
        if (std::ranges::find(state_refused_seen_, device) == state_refused_seen_.end()) {
            state_refused_seen_.push_back(device);
            report({engine::ProblemKind::plugin_state, static_cast<std::uint32_t>(device), 0});
            changed = true;
        }
    }
    return changed;
}

void StatusModel::sync_crashed_plugins(const engine::PluginHost& host, const engine::Project& project)
{
    const std::vector<engine::DeviceId> crashed = host.crashed();
    // Its last late block may be heard of only after the crash itself.
    if (std::exchange(crash_just_listed_, false)) {
        resolve(engine::ProblemKind::sandbox_late);
    }
    if (crashed.empty()) {
        follow(engine::ProblemKind::sandbox_crash, std::nullopt);
        return;
    }
    const std::string why = "crashed or stopped answering";
    std::string message = std::to_string(crashed.size()) + " plugins " + why
                          + ": they are silent until they are reloaded";
    if (crashed.size() == 1) {
        std::string name = "A plugin";
        const engine::Track* const track = project.track_with(crashed.front());
        if (const auto* const plugin =
                track != nullptr ? track->device<engine::PluginDevice>(crashed.front()) : nullptr) {
            name = plugin->own_name.empty() ? plugin->name : plugin->own_name;
        }
        message = name + " " + why + ": it is silent until it is reloaded";
    }
    const std::uint64_t before = revision_;
    follow(engine::ProblemKind::sandbox_crash, message);
    if (revision_ != before) {
        resolve(engine::ProblemKind::sandbox_late);
        crash_just_listed_ = true;
    }
}

bool StatusModel::sync_media(const engine::Project& project)
{
    std::vector<Lasting> wanted;
    for (const engine::OfflineMedia& media : project.offline_media()) {
        const std::size_t clips = media.clips.size();
        wanted.push_back({{engine::ProblemKind::missing_media,
                           static_cast<std::uint32_t>(media.clips.front()),
                           static_cast<std::int64_t>(media.fault.kind)},
                          media.fault.message + "; " + std::to_string(clips)
                              + (clips == 1 ? " clip plays" : " clips play") + " silence"});
    }
    return sync(engine::ProblemKind::missing_media, wanted, media_seen_);
}

bool StatusModel::sync_hardware(const engine::Project& project, const HardwareThere& there)
{
    std::vector<Lasting> wanted;
    const auto look_on = [&](const engine::Track& track) {
        engine::for_each_device(track.devices, [&](const engine::Device& device) {
            const auto* const effect = std::get_if<engine::EffectDevice>(&device);
            const bool passes = effect != nullptr && !engine::effect_type(effect->effect).instrument;
            if (std::string missing = missing_cables(device, there); !missing.empty()) {
                missing.front() = static_cast<char>(std::toupper(
                    static_cast<unsigned char>(missing.front())));
                wanted.push_back({{engine::ProblemKind::missing_hardware,
                                   static_cast<std::uint32_t>(engine::id_of(device)), 0},
                                  missing + ": the hardware on " + track.name
                                      + (passes ? " is passed by" : " is silent")});
            }
        });
    };
    for (const engine::Track& track : project.tracks()) {
        look_on(track);
    }
    look_on(project.main());
    return sync(engine::ProblemKind::missing_hardware, wanted, hardware_seen_);
}

bool StatusModel::sync(engine::ProblemKind kind, const std::vector<Lasting>& wanted,
                       std::vector<std::uint32_t>& seen)
{
    const auto holds = [&](std::uint32_t subject) {
        return std::ranges::any_of(
            wanted, [&](const Lasting& one) { return one.problem.subject == subject; });
    };
    std::erase_if(seen, [&](std::uint32_t subject) { return !holds(subject); });
    bool changed = drop([&](const Entry& entry) {
        return entry.problem.kind == kind && !holds(entry.problem.subject);
    });
    for (const Lasting& one : wanted) {
        if (std::ranges::find(seen, one.problem.subject) == seen.end()) {
            seen.push_back(one.problem.subject);
            report(one.problem, one.message);
            changed = true;
            continue;
        }
        // Listed, or dismissed: a change of reason or of count shows if listed.
        const auto listed = std::ranges::find_if(entries_, [&](const Entry& entry) {
            return entry.problem.kind == kind && entry.problem.subject == one.problem.subject;
        });
        if (listed != entries_.end() && listed->message != one.message) {
            listed->message = one.message;
            listed->problem = one.problem;
            ++revision_;
            changed = true;
        }
    }
    return changed;
}

void StatusModel::follow(engine::ProblemKind kind, const std::optional<std::string>& message)
{
    const auto held = followed_.find(kind);
    if (!message) {
        if (held != followed_.end()) {
            followed_.erase(held);
            resolve(kind);
        }
        return;
    }
    if (held != followed_.end() && held->second == *message) {
        return; // listed already, or dismissed
    }
    // One entry for what is one lasting problem, whose reason has changed.
    resolve(kind);
    report({kind, 0, 0}, *message);
    followed_.insert_or_assign(kind, *message);
}

void StatusModel::replace(engine::ProblemKind kind, const std::vector<std::string>& messages)
{
    (void)drop([kind](const Entry& entry) { return entry.problem.kind == kind; });
    std::uint32_t subject = 0;
    for (const std::string& message : messages) {
        report({kind, ++subject, 0}, message);
    }
}

void StatusModel::project_replaced()
{
    (void)drop([](const Entry& entry) { return about_the_project(entry.problem.kind); });
    std::erase_if(followed_, [](const auto& one) { return about_the_project(one.first); });
    // Their devices and clips were the old Project's: the same numbers name
    // others in this one.
    state_refused_seen_.clear();
    media_seen_.clear();
    hardware_seen_.clear();
}

void StatusModel::dismiss(int id)
{
    (void)drop([id](const Entry& entry) { return entry.id == id; });
}

void StatusModel::resolve(engine::ProblemKind kind, std::uint32_t subject)
{
    (void)drop([&](const Entry& entry) {
        return entry.problem.kind == kind && entry.problem.subject == subject;
    });
}

void StatusModel::follow_dropouts(std::uint64_t total)
{
    if (total <= dropouts_seen_) {
        dropouts_seen_ = total;
        return;
    }
    const std::uint64_t more = total - dropouts_seen_;
    dropouts_seen_ = total;
    dropouts_ += more;
    report({engine::ProblemKind::dropouts, 0, 0});
    // One was counted by the report.
    const auto entry = std::ranges::find_if(entries_, [](const Entry& one) {
        return one.problem.kind == engine::ProblemKind::dropouts;
    });
    entry->count += static_cast<int>(more - 1);
}

void StatusModel::reset_dropouts()
{
    dropouts_ = 0;
    resolve(engine::ProblemKind::dropouts);
}

std::vector<StatusModel::Action> StatusModel::actions_for(const Entry& entry)
{
    switch (entry.problem.kind) {
    case engine::ProblemKind::sandbox_crash: return {Action::reload};
    case engine::ProblemKind::missing_media: return {Action::search_folder, Action::link_file};
    case engine::ProblemKind::lost_sync:
    case engine::ProblemKind::audio_device:
    case engine::ProblemKind::plugin_scan: return {Action::settings};
    case engine::ProblemKind::dropouts: return {Action::reset};
    case engine::ProblemKind::recording_found:
        return {Action::place_recordings, Action::leave_recordings};
    default: return {};
    }
}

StatusModel::Wording StatusModel::worded(const Entry& entry)
{
    if (entry.problem.kind == engine::ProblemKind::dropouts) {
        return {std::to_string(entry.count) + (entry.count == 1 ? " dropout" : " dropouts"),
                "The sound was interrupted"};
    }
    Wording words{entry.message, {}};
    // Most messages say what that means after a colon or a semicolon.
    if (const auto at = entry.message.find_first_of(":;");
        at != std::string::npos && at + 2 < entry.message.size() && entry.message[at + 1] == ' ') {
        words.title = entry.message.substr(0, at);
        words.detail = entry.message.substr(at + 2);
        // Bytes of a UTF-8 letter are no lower-case letters here.
        if (words.detail[0] >= 'a' && words.detail[0] <= 'z') {
            words.detail[0] = static_cast<char>(words.detail[0] - 'a' + 'A');
        }
    }
    if (entry.count > 1) {
        words.title += " (x" + std::to_string(entry.count) + ")";
    }
    return words;
}

std::optional<std::filesystem::path> StatusModel::missing_file(const Entry& entry,
                                                               const engine::Project& project)
{
    if (entry.problem.kind != engine::ProblemKind::missing_media) {
        return std::nullopt;
    }
    for (const engine::OfflineMedia& media : project.offline_media()) {
        if (!media.clips.empty()
            && static_cast<std::uint32_t>(media.clips.front()) == entry.problem.subject) {
            return media.file;
        }
    }
    return std::nullopt;
}

std::vector<StatusModel::Entry> StatusModel::worst_first() const
{
    const auto rank = [](const Entry& entry) {
        switch (entry.problem.kind) {
        case engine::ProblemKind::sandbox_crash: return 0;
        case engine::ProblemKind::cv_clipping: return 1;
        case engine::ProblemKind::lost_sync: return 2;
        case engine::ProblemKind::missing_media:
        case engine::ProblemKind::missing_hardware: return 3;
        case engine::ProblemKind::dropouts:
        case engine::ProblemKind::slow_disk: return 4;
        default: return 5;
        }
    };
    std::vector<Entry> sorted = entries_;
    std::ranges::sort(sorted, [&rank](const Entry& one, const Entry& other) {
        return rank(one) != rank(other) ? rank(one) < rank(other) : one.last > other.last;
    });
    return sorted;
}

} // namespace evenflow::app
