// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/crash_report.hpp>

#include <evenflow/app/plugin_catalog.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace evenflow::app {

namespace {

constexpr std::string_view waiting_prefix = "new-";
constexpr char private_mark = '~';

std::string on_one_line(std::string text)
{
    std::ranges::replace_if(text, [](char c) { return c == '\n' || c == '\r'; }, ' ');
    return text;
}

std::string_view name_of(engine::ProblemKind kind)
{
    using engine::ProblemKind;
    switch (kind) {
    case ProblemKind::test: return "test";
    case ProblemKind::missing_media: return "missing media";
    case ProblemKind::missing_hardware: return "missing port or input";
    case ProblemKind::missing_plugin: return "missing plugin";
    case ProblemKind::sandbox_crash: return "a Sandbox crashed";
    case ProblemKind::sandbox_late: return "a Sandbox was late";
    case ProblemKind::lost_sync: return "lost clock";
    case ProblemKind::cv_clipping: return "CV clipping";
    case ProblemKind::audio_device: return "audio device";
    case ProblemKind::autosave: return "autosave";
    case ProblemKind::project_file: return "Project file";
    case ProblemKind::plugin_scan: return "scan for plugins";
    case ProblemKind::plugin_state: return "plugin state";
    case ProblemKind::preferences: return "preferences";
    case ProblemKind::broken_device: return "a device's signal was not finite";
    case ProblemKind::broken_loop: return "a loop of Sends grew past all bounds";
    case ProblemKind::dropouts: return "dropouts";
    case ProblemKind::slow_disk: return "the disk was too slow for a clip";
    case ProblemKind::recording: return "a recording ended by itself";
    case ProblemKind::unexpressed: return "an Instrument took no expression";
    case ProblemKind::untuned: return "an Instrument took no tunings";
    case ProblemKind::recording_found: return "a crash left recordings out of the Project";
    case ProblemKind::recording_disk: return "the disk had no room, or did not keep up";
    }
    return "unknown";
}

// "<time>-<process>.txt", without what says that it waits.
std::string own_name(const std::filesystem::path& report)
{
    const std::string name = report.filename().string();
    return name.starts_with(waiting_prefix) ? name.substr(waiting_prefix.size()) : name;
}

} // namespace

std::string describe(const Situation& situation)
{
    std::ostringstream text;
    text << "Version: " << situation.version << ", commit " << situation.commit << "\n"
         << "System: " << on_one_line(situation.system) << "\n"
         << "Audio: " << on_one_line(situation.audio) << "\n"
         << "Display: " << on_one_line(situation.display) << "\n"
         << "CPU load: " << std::lround(situation.cpu_load * 100.0) << " %\n"
         << "Dropouts: " << situation.dropouts << "\n";
    text << "\nPlugins in the Project:\n";
    for (const std::string& plugin : situation.plugins) {
        text << "  " << on_one_line(plugin) << "\n";
    }
    text << "\nProblems:\n";
    for (const StatusModel::Entry& problem : situation.problems) {
        text << "  " << name_of(problem.problem.kind);
        if (problem.count > 1) {
            text << ", " << problem.count << " times";
        }
        text << "\n" << private_mark << "    " << on_one_line(problem.message) << "\n";
    }
    text << "\nLast actions, the latest first:\n";
    for (const std::string& action : situation.actions) {
        text << "  " << on_one_line(action) << "\n";
    }
    return text.str();
}

std::vector<std::string> plugins_of(const engine::Project& project, const PluginCatalog& catalog)
{
    std::map<std::string, int> counts;
    const auto count_in = [&](const std::vector<engine::Device>& devices) {
        engine::for_each_device(devices, [&](const engine::Device& device) {
            const auto* const plugin = std::get_if<engine::PluginDevice>(&device);
            if (plugin == nullptr) {
                return;
            }
            const engine::PluginInfo* const found = catalog.find(plugin->format, plugin->plugin_id);
            const std::string version =
                found == nullptr ? "(not found by the scan)"
                                 : (found->version.empty() ? "(no version)" : found->version);
            ++counts[plugin->name + " " + version
                     + (plugin->format == engine::PluginFormat::clap ? ", CLAP" : ", VST3")];
        });
    };
    for (const engine::Track& track : project.tracks()) {
        count_in(track.devices);
    }
    count_in(project.main().devices);
    std::vector<std::string> lines;
    for (const auto& [plugin, count] : counts) {
        lines.push_back(count > 1 ? plugin + ", " + std::to_string(count) + " times" : plugin);
    }
    return lines;
}

std::vector<std::string> last_actions(const UndoHistory& history, std::size_t most)
{
    std::vector<std::string> names;
    for (std::size_t step = history.position(); step > 0 && names.size() < most; --step) {
        names.push_back(history.name(step - 1));
    }
    return names;
}

std::string report_text(const std::string& report, bool with_names)
{
    std::istringstream lines(report);
    std::string text;
    std::size_t left_out = 0;
    for (std::string line; std::getline(lines, line);) {
        if (!line.starts_with(private_mark)) {
            text += line + "\n";
        } else if (with_names) {
            text += line.substr(1) + "\n";
        } else {
            ++left_out;
        }
    }
    if (left_out > 0) {
        text += "\nLeft out: " + std::to_string(left_out)
                + (left_out == 1 ? " line" : " lines")
                + " that can name folders, files or tracks\n";
    }
    return text;
}

std::string with_answers(const std::string& doing, const std::string& broken,
                         const std::string& report)
{
    const auto said = [](const std::string& answer) {
        const std::size_t last = answer.find_last_not_of(" \n\r\t");
        return last == std::string::npos ? std::string("(not answered)")
                                         : answer.substr(0, last + 1);
    };
    return "What were you doing?\n" + said(doing) + "\n\nWhat is broken?\n" + said(broken)
           + "\n\n" + report;
}

std::vector<std::filesystem::path> CrashReports::all() const
{
    std::vector<std::filesystem::path> found;
    std::error_code failed;
    for (std::filesystem::directory_iterator each(folder_, failed), end; !failed && each != end;
         each.increment(failed)) {
        if (each->path().extension() == ".txt") {
            found.push_back(each->path());
        }
    }
    // They begin with the time in seconds, which has as many digits for the next 260 years.
    std::ranges::sort(found, [](const auto& a, const auto& b) { return own_name(a) > own_name(b); });
    return found;
}

std::optional<std::filesystem::path> CrashReports::waiting() const
{
    for (const std::filesystem::path& report : all()) {
        if (report.filename().string().starts_with(waiting_prefix)) {
            return report;
        }
    }
    return std::nullopt;
}

void CrashReports::dealt_with() const
{
    for (const std::filesystem::path& report : all()) {
        if (report.filename().string().starts_with(waiting_prefix)) {
            std::error_code ignored;
            std::filesystem::rename(report, folder_ / own_name(report), ignored);
        }
    }
}

void CrashReports::drop_old() const
{
    const std::vector<std::filesystem::path> reports = all();
    for (std::size_t n = most_kept; n < reports.size(); ++n) {
        std::error_code ignored;
        std::filesystem::remove(reports[n], ignored);
    }
}

} // namespace evenflow::app
