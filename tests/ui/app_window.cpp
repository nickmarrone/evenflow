// SPDX-License-Identifier: AGPL-3.0-or-later

#include "app_window.hpp"

#include "../support/text_file.hpp"
#include "host/plugin_paths.hpp"

#include <evenflow/app/plugin_settings.hpp>

#include <catch2/catch_test_macros.hpp>

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <map>
#include <sstream>
#include <string_view>
#include <thread>
#include <utility>

#include <signal.h>

namespace evenflow::test::ui {

namespace fs = std::filesystem;
using namespace std::chrono_literals;
using support::HarnessError;
using support::Unavailable;

namespace {

// Something the tests need is missing, which is no failure.
bool skipped = false;

std::string unescaped(std::string_view text)
{
    std::string plain;
    for (std::size_t n = 0; n < text.size(); ++n) {
        if (text[n] == '\\' && n + 1 < text.size()) {
            const char next = text[++n];
            plain += next == 't' ? '\t' : next == 'n' ? '\n' : next;
        } else {
            plain += text[n];
        }
    }
    return plain;
}

// The roles a name in a path can start with.
constexpr std::string_view roles[] = {"place", "chance", "behind", "heard", "block",
    "next change", "next action", "starts in",
    "stops in", "button", "toggle", "radio", "choice", "slider", "label", "text", "editor", "menu item",
    "menu bar", "menu", "list", "list item", "row", "cell", "group", "dialog", "window",
    "scroll bar", "component", "image", "table", "progress", "ignored",
    // What views paint themselves (painted_parts()).
    "slot", "stop mark", "track", "scene", "note", "meter", "line", "handle", "key", "time",
    "notes", "lane", "velocity", "wave", "marker", "anchor",
    "jack", "cable", "away", "still sounding", "clip", "ruler", "bars", "loop", "loop start", "loop end",
    "mark", "timeline", "time selection", "landing", "fade", "point", "hand", "handle",
    "tempo change", "time signature change", "take", "take row", "record control", "add notes",
    "waits to record", "records", "transient", "slice",
    "step", "segment", "segment end", "keyframe", "level", "position", "hint", "start", "scroll"};

bool answers_to(const Part& part, const std::string& wanted)
{
    const std::size_t colon = wanted.find(':');
    if (colon != std::string::npos) {
        const std::string_view role = std::string_view(wanted).substr(0, colon);
        if (std::ranges::find(roles, role) != std::end(roles)) {
            const std::string name = wanted.substr(colon + 1);
            return part.role == role && (name.empty() || part.name == name);
        }
    }
    return part.name == wanted;
}

std::string words(const Path& path)
{
    std::string text;
    for (const std::string& name : path) {
        text += (text.empty() ? "\"" : " > \"") + name + "\"";
    }
    return text;
}

// For the list of steps.
std::string with(const std::string& held)
{
    return held.empty() ? held : " with " + held;
}

std::string at(Point point)
{
    return " " + std::to_string(point.x) + "," + std::to_string(point.y);
}

// What the probe at `socket` answers (app/src/window_probe.hpp): nothing if it has gone, and
// none if the app does not answer in time.
std::optional<std::string> ask(const fs::path& socket, std::string_view question,
                               std::chrono::seconds most)
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const std::string path = socket.string();
    if (path.size() >= sizeof(address.sun_path)) {
        throw HarnessError("the path of the probe's socket is too long: " + path);
    }
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int connection = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    const timeval limit{.tv_sec = most.count(), .tv_usec = 0};
    (void)::setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    std::optional<std::string> told = std::string();
    if (::connect(connection, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0) {
        const std::string line = std::string(question) + '\n';
        (void)::send(connection, line.data(), line.size(), MSG_NOSIGNAL);
        std::string text;
        char buffer[16'384];
        ssize_t got = 0;
        while ((got = ::read(connection, buffer, sizeof(buffer))) > 0) {
            text.append(buffer, static_cast<std::size_t>(got));
        }
        if (got == 0) {
            told = std::move(text);
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            told.reset();
        }
    }
    ::close(connection);
    return told;
}

// A program that writes down what it is asked to open.
void write_opener(const fs::path& program, const fs::path& list)
{
    support::write_file(program, "#!/bin/sh\necho \"$1\" >> '" + list.string() + "'\n");
    ::chmod(program.c_str(), 0700);
}

std::string key_name(const std::string& key)
{
    static const std::map<std::string, std::string> names{
        {"ctrl", "Control_L"}, {"shift", "Shift_L"}, {"alt", "Alt_L"},
        {"space", "space"}, {"return", "Return"}, {"escape", "Escape"},
        {"delete", "Delete"}, {"backspace", "BackSpace"}, {"tab", "Tab"},
        {"left", "Left"}, {"right", "Right"}, {"up", "Up"}, {"down", "Down"},
        {"f2", "F2"}, {"home", "Home"}, {"end", "End"}, {"page up", "Page_Up"}, {"page down", "Page_Down"},
        {"comma", "comma"}, {"period", "period"}, {"plus", "plus"},
        {"minus", "minus"}, {"equal", "equal"}, {"f6", "F6"}, {"f10", "F10"}};
    const auto found = names.find(key);
    if (found != names.end()) {
        return found->second;
    }
    if (key.size() == 1) {
        return key;
    }
    throw HarnessError("no key is called " + key);
}

std::vector<std::string> split_keys(const std::string& keys)
{
    std::vector<std::string> names;
    std::istringstream in(keys);
    for (std::string key; std::getline(in, key, '+');) {
        names.push_back(key_name(key));
    }
    return names;
}

} // namespace

// Under a sanitizer, beside other tests, the app may need a minute to render a file.
const std::chrono::seconds AppWindow::usual_patience = EVENFLOW_SANITIZED != 0 ? 90s : 30s;

// ---- Look ------------------------------------------------------------------------

Look::Look(const std::string& told)
{
    std::istringstream lines(told);
    std::vector<std::size_t> open; // the part at each depth, down to the last one
    for (std::string line; std::getline(lines, line);) {
        std::vector<std::string> fields;
        std::istringstream in(line);
        for (std::string field; std::getline(in, field, '\t');) {
            fields.push_back(unescaped(field));
        }
        fields.resize(11);
        const auto flag = [&fields](char letter) {
            return fields[4].find(letter) != std::string::npos;
        };
        Part part{.role = fields[1], .name = fields[2], .value = fields[3], .tip = fields[9],
                  .colour = fields[10],
                  .enabled = flag('e'), .on = flag('o'), .focused = flag('f'),
                  .selected = flag('s'), .pending = flag('p'), .covered = flag('c'),
                  .blocked = flag('b'), .unnamed = flag('u'),
                  .out_of_reach = flag('x'), .keys_nowhere = flag('n'), .x = std::stoi(fields[5]), .y = std::stoi(fields[6]),
                  .width = std::stoi(fields[7]), .height = std::stoi(fields[8]),
                  .depth = std::stoi(fields[0]), .inside = std::nullopt};
        const auto depth = static_cast<std::size_t>(part.depth);
        open.resize(std::min(open.size(), depth));
        if (!open.empty()) {
            part.inside = open.back();
        }
        open.push_back(parts_.size());
        parts_.push_back(std::move(part));
    }
}

std::vector<Part> Look::find(const Path& path) const
{
    std::vector<Part> found;
    for (std::size_t n = 0; n < parts_.size(); ++n) {
        // A label that is typed in holds a field with its name: they are one thing.
        const auto within = parts_[n].inside;
        const bool same = within && parts_[*within].role == parts_[n].role
                          && parts_[*within].name == parts_[n].name && fits(*within, path);
        if (fits(n, path) && !same) {
            found.push_back(parts_[n]);
        }
    }
    return found;
}

bool Look::fits(std::size_t part, const Path& path) const
{
    if (path.empty() || !answers_to(parts_[part], path.back())) {
        return false;
    }
    std::size_t left = path.size() - 1;
    for (auto at = parts_[part].inside; at && left > 0; at = parts_[*at].inside) {
        if (answers_to(parts_[*at], path[left - 1])) {
            --left;
        }
    }
    return left == 0;
}

std::string Look::text(const Path& path) const
{
    std::ostringstream out;
    int under = path.empty() ? -1 : 1000; // the depth of the part being told
    for (std::size_t n = 0; n < parts_.size(); ++n) {
        const Part& part = parts_[n];
        if (part.depth <= under) {
            under = path.empty() || fits(n, path) ? part.depth : 1000;
            if (under == 1000) {
                continue;
            }
        } else if (under == 1000) {
            continue;
        }
        out << std::string(static_cast<std::size_t>(part.depth) * 2, ' ') << part.role << " \""
            << part.name << '"';
        if (!part.value.empty() && part.value != part.name) {
            out << " = \"" << part.value << '"';
        }
        out << " (" << part.x << ',' << part.y << ' ' << part.width << 'x' << part.height << ')'
            << (part.enabled ? "" : " disabled") << (part.on ? " on" : "")
            << (part.focused ? " focused" : "") << (part.selected ? " selected" : "")
            << (part.pending ? " pending" : "") << (part.covered ? " covered" : "")
            << (part.blocked ? " blocked" : "") << (part.unnamed ? " unnamed" : "")
            << (part.out_of_reach ? " out-of-reach" : "");
        if (!part.colour.empty()) {
            out << " #" << part.colour;
        }
        if (!part.tip.empty()) {
            out << " tip \"" << part.tip << '"';
        }
        out << '\n';
    }
    return out.str();
}

// ---- The app ---------------------------------------------------------------------

AppWindow::AppWindow() : AppWindow(Options{}) {}

AppWindow::AppWindow(Options options)
    : options_(std::move(options)),
      home_(folder_.path() / "home"),
      settings_(home_ / ".config" / "Evenflow"),
      temporary_(folder_.path() / "tmp"),
      probe_(folder_.path() / "probe")
{
    const auto step = Evidence::of_this_test().step("make the desktop and its sound server");
    try {
        desktop_ = std::make_unique<Desktop>(options_.scale);
        if (options_.sound) {
            sound_ = std::make_unique<support::PipeWireDaemon>(
                support::Pace::real_time, options_.real_time ? support::ClientPriority::real_time
                                                             : support::ClientPriority::ordinary);
        }
    } catch (const Unavailable& reason) {
        skipped = true;
        SKIP(reason.what());
    }
    for (const fs::path& folder : {settings_, temporary_, folder_.path() / "bin"}) {
        fs::create_directories(folder);
    }
    write_opener(folder_.path() / "bin" / "xdg-open", folder_.path() / "opened");
    support::write_file(folder_.path() / "alsa.conf", "");

    // The plugins installed on this machine are none of the test's business.
    namespace tp = evenflow::test_plugins;
    app::PluginSettings plugins;
    engine::ScanEnvironment machine;
    machine.home = home_;
    const auto standard = engine::standard_plugin_folders(machine);
    for (const engine::ScanFolder& folder : standard) {
        plugins.set_standard_enabled(folder.path, false);
    }
    if (options_.test_plugins) {
        for (const tp::Format format : {tp::Format::clap, tp::Format::vst3}) {
            plugins.add_folder(tp::plugin_bundle(format, "recorder-effect").parent_path(),
                               standard);
        }
    }
    if (!app::save_plugin_settings(app::plugin_settings_file(settings_), plugins)) {
        FAIL("the plugin settings cannot be written");
    }
    if (options_.prepare) {
        options_.prepare(*this);
    }
    start();
}

AppWindow::~AppWindow()
{
    if (app_ != nullptr && std::uncaught_exceptions() == 0) {
        note_lost_keys();
        // It may have quit, but not crashed after the last step.
        if (!app_->running() && app_->exit_code() != 0) {
            FAIL_CHECK("the app crashed: " << last_words());
        }
        CHECK(log_is_clean());
        // Whatever a test sees can be used with the keys alone, and says what it is
        // (UI-64, UI-65, TEST-11).
        std::string gaps;
        for (const std::string& gap : gaps_) {
            gaps += "  " + gap + '\n';
        }
        INFO(gaps);
        CHECK(gaps_.empty());
    }
}

bool AppWindow::log_is_clean() const
{
    const std::string log = app_->log_tail(1'000'000);
    const std::size_t found = log.find("JUCE Assertion failure");
    if (found != std::string::npos) {
        UNSCOPED_INFO(log.substr(found, 400));
    }
    return found == std::string::npos;
}

std::string AppWindow::last_words(std::size_t of_log) const
{
    std::string said = app_->log_tail(of_log);
    if (app_->running()) {
        return said;
    }
    said += "\n(the app has gone, with exit code " + std::to_string(app_->exit_code().value_or(-1))
            + ")";
    std::error_code none;
    for (const fs::directory_entry& report : fs::directory_iterator(settings_ / "reports", none)) {
        said += "\n" + read_text(report.path());
    }
    return said;
}

void AppWindow::start()
{
    std::vector<std::string> environment =
        sound_ ? sound_->client_environment() : support::clean_environment();
    std::erase_if(environment, [](const std::string& entry) {
        return entry.starts_with("PATH=") || entry.starts_with("TMPDIR=")
               || entry.starts_with("XDG_CONFIG_HOME=") || entry.starts_with("LD_LIBRARY_PATH=")
               || entry.starts_with("CLAP_PATH=");
    });
    environment.push_back("PATH=" + (folder_.path() / "bin").string());
    environment.push_back("TMPDIR=" + temporary_.string());
    environment.push_back("HOME=" + home_.string());
    environment.push_back("XDG_CONFIG_HOME=" + (home_ / ".config").string());
    environment.push_back("DISPLAY=" + desktop_->display());
    environment.push_back("ALSA_CONFIG_PATH=" + (folder_.path() / "alsa.conf").string());
    environment.push_back("EVENFLOW_WINDOW_PROBE=" + probe_.string());
    // glibc overwrites memory that is freed, so that whatever still uses it goes wrong here
    // and not only now and then. Its cache for each thread would leave small pieces as they are.
    environment.push_back("GLIBC_TUNABLES=glibc.malloc.perturb=165:glibc.malloc.tcache_count=0");
    if (options_.parts_sheet) {
        environment.push_back("EVENFLOW_PARTS_SHEET=1");
    }
    environment.push_back("EVENFLOW_TEST_PLUGIN_LOG=" + (folder_.path() / "plugins.log").string());
    if (!options_.plugin_editor.empty()) {
        environment.push_back("EVENFLOW_TEST_PLUGIN_EDITOR=" + options_.plugin_editor);
    }
    if (!options_.plugin_scan.empty()) {
        environment.push_back("EVENFLOW_TEST_PLUGIN_SCAN_BEHAVIOUR=" + options_.plugin_scan);
    }
    if (!sound_) {
        // No server is started, nor any of the user's found.
        environment.push_back("JACK_NO_START_SERVER=1");
        environment.push_back("XDG_RUNTIME_DIR=" + folder_.path().string());
    }
    const auto step = Evidence::of_this_test().step("start the app");
    views_due_ = false;
    std::error_code ignored;
    fs::remove(probe_, ignored); // one that crashed leaves it
    log_ = folder_.path()
           / (logs_.empty() ? "app.log" : "app-" + std::to_string(logs_.size() + 1) + ".log");
    logs_.push_back(log_);
    const fs::path program = options_.program.empty() ? fs::path(EVENFLOW_APP) : options_.program;
    std::vector<std::string> command;
    if (sound_) {
        command.push_back(sound_->pw_jack().string());
    }
#ifdef EVENFLOW_TEMPO_SYNC_PEERS
    if (options_.beside_peer) {
        // --die-with-parent: nothing stays when the test ends the app.
        command.insert(command.begin(),
                       {"/usr/bin/bwrap", "--dev-bind", "/", "/", "--unshare-net",
                        "--die-with-parent", EVENFLOW_TEMPO_SYNC_PEERS, "beside"});
    }
#endif
    command.push_back(program.string());
    app_ = std::make_unique<support::ChildProcess>(support::ChildProcess::Spec{
        .program = command.front(),
        .args = {command.begin() + 1, command.end()},
        .working_folder = home_,
        .environment = environment,
        .log = log_,
        .hold_stdin = false});
    const bool shown = support::wait_until(
        [this] {
            return !app_->running() || (fs::exists(probe_) && !look_now().find({"Transport"}).empty());
        },
        usual_patience);
    if (!shown || !app_->running()) {
        // Room for a sanitizer's whole report.
        FAIL("the app did not show its window: " << last_words(40'000));
    }
}

void AppWindow::start_beside(const fs::path& program, std::vector<std::string> args)
{
    REQUIRE(sound_ != nullptr);
    args.insert(args.begin(), program.string());
    beside_.push_back(std::make_unique<support::ChildProcess>(support::ChildProcess::Spec{
        .program = sound_->pw_jack(),
        .args = std::move(args),
        .working_folder = home_,
        .environment = sound_->client_environment(),
        .log = folder_.path() / "beside.log",
        .hold_stdin = false}));
}

void AppWindow::hold_up(std::chrono::milliseconds time)
{
    const auto step = Evidence::of_this_test().step("stop the app for " + std::to_string(time.count()) + " ms");
    REQUIRE(app_->running());
    REQUIRE(::kill(app_->pid(), SIGSTOP) == 0);
    std::this_thread::sleep_for(time);
    REQUIRE(::kill(app_->pid(), SIGCONT) == 0);
}

void AppWindow::stop_for_good()
{
    REQUIRE(::kill(app_->pid(), SIGSTOP) == 0);
}

void AppWindow::crash_and_restart()
{
    const auto step = Evidence::of_this_test().step("crash the app");
    app_->kill_now();
    start();
}

void AppWindow::restart_after_quit()
{
    const auto step = Evidence::of_this_test().step("wait for the app to quit");
    if (!app_->wait_for_exit(options_.patience)) {
        FAIL("the app did not quit");
    }
    REQUIRE(app_->exit_code() == 0);
    REQUIRE(log_is_clean());
    start();
}

std::vector<Evidence::Writer> AppWindow::evidence() const
{
    const auto copy = [](const fs::path& file) {
        return [file](const fs::path& folder) {
            if (fs::exists(file)) {
                fs::copy_file(file, folder / file.filename());
            }
        };
    };
    std::vector<Evidence::Writer> writers;
    if (desktop_) {
        writers.emplace_back([this](const fs::path& folder) { save_picture(folder / "screen.png"); });
    }
    for (const fs::path& log : logs_) {
        writers.push_back(copy(log));
    }
    writers.push_back(copy(folder_.path() / "plugins.log"));
    writers.push_back(copy(folder_.path() / "beside.log"));
    if (sound_) {
        writers.emplace_back([this](const fs::path& folder) {
            support::write_file(folder / "sound-server.log", sound_->log_tail(1'000'000));
        });
    }
    writers.emplace_back([this](const fs::path& folder) {
        std::error_code none;
        for (const auto& report : fs::directory_iterator(settings_ / "reports", none)) {
            fs::copy_file(report.path(), folder / report.path().filename());
        }
    });
    // Last, as an app that hangs does not answer.
    if (app_) {
        writers.emplace_back([this](const fs::path& folder) {
            const auto told = ask(probe_, "look", 10s);
            support::write_file(folder / "parts.txt",
                                told ? Look(*told).text() : "the app does not answer\n");
            if (told) {
                support::write_file(folder / "pending.txt",
                                    ask(probe_, "pending", 10s).value_or(std::string{}) + '\n');
            }
        });
    }
    return writers;
}

AppWindow::Watched::Watched(const AppWindow& window) : exceptions_(std::uncaught_exceptions())
{
    Evidence::of_this_test().set_source([&window] { return window.evidence(); });
}

AppWindow::Watched::~Watched()
{
    Evidence& evidence = Evidence::of_this_test();
    if (std::uncaught_exceptions() > exceptions_ && !skipped) {
        (void)evidence.keep("the test was left by an exception");
    }
    evidence.set_source({});
}

// ---- Looking -----------------------------------------------------------------------

Look AppWindow::look() const
{
    if (views_due_) {
        views_due_ = false;
        wait_to_be("shown");
    }
    return look_now();
}

void AppWindow::handled()
{
    views_due_ = false; // whatever was due is so anew
    wait_to_be("handled");
    views_due_ = true;
}

void AppWindow::wait_to_be(const char* state) const
{
    if (ask(probe_, state, options_.patience)) {
        return; // it is, or the app has gone, which whatever comes next notices
    }
    const auto pending = ask(probe_, "pending", 2s);
    FAIL("the app is stuck: the last step is not " << state << ", and "
                                                   << (pending ? "waits for " + *pending
                                                               : "it does not answer"));
}

Look AppWindow::look_now() const
{
    if (const auto told = ask(probe_, "look", options_.patience)) {
        Look seen(*told);
        note_gaps(seen);
        return seen;
    }
    return Look({});
}

void AppWindow::note_gaps(const Look& seen) const
{
    const auto& parts = seen.parts();
    for (const Part& part : parts) {
        if (!part.unnamed && !part.out_of_reach) {
            continue;
        }
        std::string where;
        for (auto at = part.inside; at; at = parts[*at].inside) {
            if (!parts[*at].name.empty()) {
                where = "\"" + parts[*at].name + "\" > " + where;
            }
        }
        gaps_.insert(where + part.role + " \"" + part.name + '"' + (part.unnamed ? " has no name" : "")
                     + (part.out_of_reach ? " is not reached by Tab" : ""));
    }
}

void AppWindow::note_lost_keys() const
{
    const auto nowhere = [this] {
        const Look seen = look_now();
        had_keys_ = had_keys_ || std::ranges::any_of(seen.parts(), &Part::focused);
        return std::ranges::any_of(seen.parts(), &Part::keys_nowhere);
    };
    // For a moment that is so whenever a window or a menu closes, for longer under a sanitizer.
    constexpr auto moment = EVENFLOW_SANITIZED != 0 ? 5'000ms : 700ms;
    if (!nowhere() || !had_keys_ || support::wait_until([&] { return !nowhere(); }, moment)) {
        return;
    }
    gaps_.insert("nothing has the keys after the step on " + last_step_);
    // The test fails at its end, when the window no longer shows it.
    (void)Evidence::of_this_test().keep("nothing has the keys after the step on " + last_step_);
    had_keys_ = false; // told once
}

bool AppWindow::shows(const Path& path) const
{
    return !look().find(path).empty();
}

Part AppWindow::part(const Path& path) const
{
    note_lost_keys();
    last_step_ = words(path);
    std::vector<Part> found;
    const auto step = Evidence::of_this_test().step("find " + words(path));
    // The views have shown what the last step did, and are laid out whenever the app answers:
    // where it is now it stays.
    const bool there = support::wait_until(
        [&] {
            found = look().find(path);
            return found.size() == 1;
        },
        options_.patience);
    if (!there) {
        FAIL((found.empty() ? "nothing is " : "more than one thing is ")
             << words(path) << (app_->running() ? "" : " (the app has gone)"));
    }
    return found.front();
}

void AppWindow::wait_until(const std::string& what, const std::function<bool()>& condition) const
{
    const auto step = Evidence::of_this_test().step("wait: " + what);
    if (!support::wait_until(condition, options_.patience)) {
        FAIL("waited in vain: " << what << "\nThe app's log ends:\n" << last_words());
    }
}

void AppWindow::wait_until(const Path& path, const std::string& what,
                           const std::function<bool(const Part&)>& condition) const
{
    wait_until(words(path) + " " + what, [&] {
        const auto found = look_now().find(path);
        Evidence::of_this_test().saw(
            found.size() != 1 ? std::to_string(found.size()) + " of them"
                              : '"' + found.front().value + '"' + (found.front().on ? " on" : "")
                                    + (found.front().enabled ? "" : " disabled")
                                    + (found.front().focused ? " focused" : "")
                                    + (found.front().selected ? " selected" : ""));
        return found.size() == 1 && condition(found.front());
    });
}

void AppWindow::keep_picture(const std::string& name) const
{
    const auto folder = std::filesystem::path(EVENFLOW_UI_FAILURES).parent_path() / "ui-pictures";
    std::filesystem::create_directories(folder);
    save_picture(folder / (name + ".png"));
}

void AppWindow::wait_for(const Path& path) const
{
    wait_until(words(path) + " shows", [&] { return !look_now().find(path).empty(); });
}

void AppWindow::wait_gone(const Path& path) const
{
    wait_until(words(path) + " goes", [&] { return !shows(path); });
}

void AppWindow::wait_value(const Path& path, const std::string& value) const
{
    std::string last;
    const auto step =
        Evidence::of_this_test().step("wait: " + words(path) + " shows \"" + value + '"');
    const bool reached = support::wait_until(
        [&] {
            const auto found = look_now().find(path);
            last = found.size() == 1 ? found.front().value
                   : found.empty()    ? std::string("(not there)")
                                      : "(" + std::to_string(found.size()) + " of them)";
            Evidence::of_this_test().saw(last);
            return last == value;
        },
        options_.patience);
    if (!reached) {
        FAIL(words(path) << " shows \"" << last << "\", not \"" << value << '"'
                         << "\nThe app's log ends:\n"
                         << last_words() << '\n'
                         << words({path.front()}) << " holds:\n"
                         << look().text({path.front()}));
    }
}

Part AppWindow::ready(const Path& path) const
{
    Part found = part(path);
    if (!found.covered && !found.blocked && !desktop_->activate_window_at(found.centre())
        && found.enabled) {
        return found;
    }
    const bool workable = support::wait_until(
        [&] {
            found = part(path);
            return !found.covered && !found.blocked && found.enabled;
        },
        options_.patience);
    if (!workable) {
        FAIL(words(path) << " cannot be clicked: it is "
                         << (!found.enabled  ? "disabled"
                             : found.blocked ? "behind a dialog"
                                             : "covered"));
    }
    return found;
}

// ---- Doing -------------------------------------------------------------------------

void AppWindow::hold(const std::string& keys, bool down)
{
    for (const std::string& key : split_keys(keys)) {
        down ? desktop_->key_down(key) : desktop_->key_up(key);
    }
}

void AppWindow::click_point(Point at, Button button, int times, const std::string& held)
{
    // Two clicks meant as two are not a double-click.
    if (at == last_click_) {
        std::this_thread::sleep_until(last_click_time_ + 600ms);
    }
    desktop_->move_to(at);
    hold(held, true);
    handled();
    for (int n = 0; n < times; ++n) {
        // Together, however slow the app: a button that is down for 300 ms is no click to JUCE,
        // and opens no field.
        desktop_->press(button);
        desktop_->release(button);
    }
    handled(); // before the keys go: the app may ask what is held now
    hold(held, false);
    last_click_ = at;
    last_button_ = button;
    last_click_time_ = std::chrono::steady_clock::now();
    handled();
}

void AppWindow::click(const Path& path, const std::string& held)
{
    const auto step = Evidence::of_this_test().step("click " + words(path) + with(held));
    click_point(ready(path).centre(), Button::left, 1, held);
}

void AppWindow::right_click(const Path& path)
{
    const auto step = Evidence::of_this_test().step("right-click " + words(path));
    click_point(ready(path).centre(), Button::right, 1, {});
}

void AppWindow::double_click(const Path& path)
{
    const auto step = Evidence::of_this_test().step("double-click " + words(path));
    click_point(ready(path).centre(), Button::left, 2, {});
}

void AppWindow::click_at(const Path& path, Point offset, const std::string& held)
{
    const auto step = Evidence::of_this_test().step("click " + words(path) + at(offset) + with(held));
    const Part target = ready(path);
    click_point({target.x + offset.x, target.y + offset.y}, Button::left, 1, held);
}

void AppWindow::double_click_at(const Path& path, Point offset, const std::string& held)
{
    const auto step = Evidence::of_this_test().step("double-click " + words(path) + at(offset) + with(held));
    const Part target = ready(path);
    click_point({target.x + offset.x, target.y + offset.y}, Button::left, 2, held);
}

void AppWindow::right_click_at(const Path& path, Point offset)
{
    const auto step = Evidence::of_this_test().step("right-click " + words(path) + at(offset));
    const Part target = ready(path);
    click_point({target.x + offset.x, target.y + offset.y}, Button::right, 1, {});
}

void AppWindow::drag_points(Point from, Point to, const std::string& held,
                            const std::function<void()>& meanwhile)
{
    if (from == last_click_) {
        std::this_thread::sleep_until(last_click_time_ + 600ms);
    }
    desktop_->move_to(from);
    hold(held, true);
    desktop_->press(Button::left);
    handled();
    constexpr int steps = 12;
    for (int n = 1; n <= steps; ++n) {
        desktop_->move_to(
            {from.x + (to.x - from.x) * n / steps, from.y + (to.y - from.y) * n / steps});
        handled();
    }
    if (meanwhile) {
        meanwhile();
    }
    // JUCE can ask X whether the button is still down as it takes a move: were it up already,
    // the drag of a slow app would end before the moves that still wait.
    handled();
    desktop_->release(Button::left);
    handled();
    hold(held, false);
    last_click_ = to;
    last_click_time_ = std::chrono::steady_clock::now();
    handled();
}

void AppWindow::press_and_hold(const Path& path, const std::function<void()>& meanwhile)
{
    const auto step = Evidence::of_this_test().step("hold the button on " + words(path));
    hold_point(ready(path).centre(), meanwhile);
}

void AppWindow::press_and_hold_at(const Path& path, Point offset,
                                  const std::function<void()>& meanwhile)
{
    const auto step = Evidence::of_this_test().step("hold the button on " + words(path) + at(offset));
    const Part part = ready(path);
    hold_point({part.x + offset.x, part.y + offset.y}, meanwhile);
}

void AppWindow::hold_key(const std::string& keys, const std::function<void()>& meanwhile)
{
    const auto step = Evidence::of_this_test().step("hold " + keys);
    wait_for_keyboard();
    hold(keys, true);
    handled();
    try {
        meanwhile();
    } catch (...) {
        hold(keys, false);
        throw;
    }
    hold(keys, false);
    handled();
}

void AppWindow::hold_point(Point at, const std::function<void()>& meanwhile)
{
    if (at == last_click_) {
        std::this_thread::sleep_until(last_click_time_ + 600ms);
    }
    desktop_->move_to(at);
    desktop_->press(Button::left);
    handled();
    try {
        meanwhile();
    } catch (...) {
        desktop_->release(Button::left);
        throw;
    }
    desktop_->release(Button::left);
    last_click_ = at;
    last_click_time_ = std::chrono::steady_clock::now();
    handled();
}

void AppWindow::drag(const Path& path, int dx, int dy, const std::string& held)
{
    const auto step = Evidence::of_this_test().step("drag " + words(path) + " by" + at({dx, dy}) + with(held));
    const Point from = ready(path).centre();
    drag_points(from, {from.x + dx, from.y + dy}, held);
}

void AppWindow::drag_at(const Path& path, Point from, Point to, const std::string& held)
{
    const auto step = Evidence::of_this_test().step("drag " + words(path) + at(from) + " to" + at(to) + with(held));
    const Part target = ready(path);
    drag_points({target.x + from.x, target.y + from.y}, {target.x + to.x, target.y + to.y}, held);
}

void AppWindow::drag_to(const Path& from, const Path& to, const std::string& held,
                        const std::function<void()>& meanwhile)
{
    const auto step = Evidence::of_this_test().step("drag " + words(from) + " to " + words(to) + with(held));
    const Point end = part(to).centre();
    drag_points(ready(from).centre(), end, held, meanwhile);
}

void AppWindow::drag_through(const Path& from, const Path& over, const Path& to, Point offset,
                             const std::function<void()>& meanwhile)
{
    const auto step = Evidence::of_this_test().step(
        "drag " + words(from) + " over " + words(over) + " to " + words(to) + at(offset));
    drag_to(from, over, {}, [&] {
        const Point start = part(over).centre();
        const Part there = part(to);
        const Point end{there.x + offset.x, there.y + offset.y};
        constexpr int steps = 12;
        for (int n = 1; n <= steps; ++n) {
            desktop_->move_to({start.x + (end.x - start.x) * n / steps,
                               start.y + (end.y - start.y) * n / steps});
            handled();
        }
        if (meanwhile) {
            meanwhile();
        }
    });
}

void AppWindow::scroll(const Path& path, int notches_up, const std::string& held)
{
    const Part target = ready(path);
    scroll_at(path, {target.width / 2, target.height / 2}, notches_up, held);
}

void AppWindow::scroll_at(const Path& path, Point offset, int notches_up,
                          const std::string& held)
{
    const auto step = Evidence::of_this_test().step(
        "turn the wheel over " + words(path) + " by " + std::to_string(notches_up) + with(held));
    const Part target = ready(path);
    scroll_at({target.x + offset.x, target.y + offset.y}, notches_up, held);
}

void AppWindow::scroll_at(Point at, int notches_up, const std::string& held)
{
    desktop_->move_to(at);
    hold(held, true);
    for (int n = 0; n < std::abs(notches_up); ++n) {
        desktop_->turn_wheel(notches_up > 0);
        handled();
    }
    hold(held, false);
    handled();
}

void AppWindow::hover(const Path& path)
{
    const auto step = Evidence::of_this_test().step("point at " + words(path));
    desktop_->move_to(part(path).centre());
    handled();
}

void AppWindow::wait_for_keyboard()
{
    // A window just opened takes a moment to get it. A plugin's window, which
    // the app knows nothing of, may have it for longer. And a menu that is about to
    // close may have it still, and leave it to no window.
    (void)support::wait_until(
        [this] {
            desktop_->give_keyboard_to_the_top();
            const Look now = look_now();
            return std::ranges::any_of(now.parts(), &Part::focused);
        },
        500ms);
}

void AppWindow::press(const std::string& keys)
{
    press_at_once({keys});
}

void AppWindow::press_at_once(const std::vector<std::string>& all)
{
    std::string said = "press";
    for (const std::string& keys : all) {
        said += " " + keys;
    }
    const auto step = Evidence::of_this_test().step(said);
    wait_for_keyboard();
    for (const std::string& keys : all) {
        const std::vector<std::string> names = split_keys(keys);
        for (const std::string& key : names) {
            desktop_->key_down(key);
        }
        for (auto key = names.rbegin(); key != names.rend(); ++key) {
            desktop_->key_up(*key);
        }
    }
    handled();
}

bool AppWindow::keys_in(const std::string& area)
{
    const Look now = look();
    const auto& parts = now.parts();
    for (const Part& part : parts) {
        if (!part.focused) {
            continue;
        }
        if (part.name == area) {
            return true;
        }
        for (auto at = part.inside; at; at = parts[*at].inside) {
            if (parts[*at].name == area) {
                return true;
            }
        }
    }
    return false;
}

void AppWindow::tab_to(const Path& path)
{
    const auto step = Evidence::of_this_test().step("press Tab until " + words(path) + " has the keys");
    std::string stops;
    // More than there are controls in an area.
    for (int n = 0; n < 200; ++n) {
        const Look now = look_now();
        if (std::ranges::any_of(now.find(path), &Part::focused)) {
            return;
        }
        const auto at = std::ranges::find_if(now.parts(), &Part::focused);
        stops += "\n  " + (at != now.parts().end() ? at->role + " \"" + at->name + "\"" : "nothing");
        press("tab");
    }
    FAIL("Tab does not come to " << words(path) << ", but to" << stops);
}

void AppWindow::type(const std::string& text)
{
    const auto step = Evidence::of_this_test().step("type \"" + text + '"');
    wait_for_keyboard();
    for (const char character : text) {
        desktop_->type(character);
        handled();
    }
}

void AppWindow::enter(const Path& field, const std::string& text)
{
    const auto step = Evidence::of_this_test().step("enter \"" + text + "\" into " + words(field));
    click(field);
    press("ctrl+a");
    if (text.empty()) {
        press("delete");
    } else {
        type(text);
    }
    press("return");
}

void AppWindow::set(const Path& slider, const std::string& text)
{
    const auto step = Evidence::of_this_test().step("set " + words(slider) + " to \"" + text + '"');
    wait_for(slider);
    Path box = slider;
    box.emplace_back("ignored:");
    if (shows(box)) {
        enter(box, text);
        return;
    }
    // One without a number opens a field over itself.
    right_click(slider);
    pick({"Type a value..."});
    Path field = slider;
    field.emplace_back("editor:Value");
    wait_until(field, "has the keyboard", [](const Part& part) { return part.focused; });
    press("ctrl+a");
    type(text);
    press("return");
    wait_gone(field);
}

void AppWindow::pick(const std::vector<std::string>& items)
{
    const auto step = Evidence::of_this_test().step("pick " + words(items));
    const Point opener = last_click_;
    const Button button = last_button_;
    int opened_again = 0;
    int missed = 0;
    const auto open_again = [&](const Path& path) {
        if (++opened_again > 3) {
            FAIL(words(path) << " kept going before it could be clicked");
        }
        click_point(opener, button, 1, {});
    };
    // The item, where it is offered: an item of a submenu can have the name of one in the
    // menu it opened from, which is not the one meant.
    const auto offered = [&](std::size_t n) {
        const Look now = look_now();
        std::vector<Part> found = now.find({"menu item:" + items[n]});
        if (n != 0) {
            const std::vector<Part> parents = now.find({"menu item:" + items[n - 1]});
            std::erase_if(found, [&](const Part& part) {
                return std::ranges::find(parents, part.inside, &Part::inside) != parents.end();
            });
        }
        return found;
    };
    for (std::size_t n = 0; n < items.size();) {
        const Path path{"menu item:" + items[n]};
        if (n != 0 && opened_again == 0) {
            const Path parent{"menu item:" + items[n - 1]};
            wait_until(words(path) + " shows, or its menu has gone",
                       [&] { return !offered(n).empty() || !shows(parent); });
            if (offered(n).empty()) {
                open_again(path);
                n = 0;
                continue;
            }
        }
        wait_until(words(path) + " shows", [&] { return !offered(n).empty(); });
        // JUCE's menus take no notice of a click in their first 250 ms.
        std::this_thread::sleep_for(260ms);
        // A menu acts on the item it has lit, which it lights once it has seen the pointer
        // arrive: in a busy app a click straight away can come first, and do nothing. So
        // point at the item and wait for it to light, moving the pointer again now and then.
        // A submenu can close as the pointer crosses its menu: then open it all again.
        std::optional<Point> at; // none once it is gone
        int nudge = 0;
        const bool lit = support::wait_until(
            [&] {
                const auto found = offered(n);
                if (found.size() != 1) {
                    at.reset();
                    return true;
                }
                at = found.front().centre();
                desktop_->move_to({at->x + (nudge++ % 2), at->y});
                wait_to_be("handled");
                if (nudge > 1) {
                    std::this_thread::sleep_for(50ms); // it may look at the pointer only now and then
                }
                // A menu too long for the screen scrolls while the pointer is near its end.
                const auto now = offered(n);
                return now.size() == 1 && now.front().selected
                       && now.front().centre() == found.front().centre();
            },
            options_.patience);
        if (!lit || !at || offered(n).empty()) {
            open_again(path);
            n = 0;
            continue;
        }
        click_point(*at, Button::left, 1, {});
        // One that scrolled away from under the click is still open.
        if (n + 1 == items.size()
            && !support::wait_until([&] { return offered(n).empty(); }, 2s)) {
            if (++missed > 3) {
                FAIL(words(path) << " was clicked, and its menu stays open");
            }
            continue;
        }
        ++n;
    }
}

void AppWindow::pick_from_menu(const std::vector<std::string>& items)
{
    const auto step = Evidence::of_this_test().step("pick from the menu bar " + words(items));
    const Path menu{"menu bar:", "menu item:" + items.front()};
    click(menu);
    // A click that comes while the last menu still goes away lights the bar and opens nothing.
    const Path opened{"menu:"};
    for (int again = 0; again < 3 && !support::wait_until([&] { return shows(opened); }, 2s);
         ++again) {
        click(menu);
    }
    // A slow app can open it before it has done what was picked from the menu before, and then
    // offers what was right until that: so open it anew.
    const Path first{"menu item:" + items.at(1)};
    for (int again = 0; again < 3 && !support::wait_until([&] { return shows(first); }, 5s);
         ++again) {
        press("escape");
        wait_gone(opened);
        click(menu);
    }
    pick({items.begin() + 1, items.end()});
}

void AppWindow::choose(const Path& box, const std::string& item)
{
    const auto step = Evidence::of_this_test().step("choose \"" + item + "\" from " + words(box));
    click(box);
    pick({item});
}

// ---- Windows -----------------------------------------------------------------------

std::vector<std::string> AppWindow::window_titles() const
{
    std::vector<std::string> titles;
    for (const auto& window : desktop_->windows()) {
        if (!window.title.empty()) {
            titles.push_back(window.title);
        }
    }
    return titles;
}

void AppWindow::answer_chooser(const std::string& title, const fs::path& file)
{
    const auto step = Evidence::of_this_test().step("answer \"" + title + "\" with " + file.string());
    // JUCE's own chooser, since there is no other here.
    const std::string window = "window:" + title;
    click({window, "editor:File name"});
    press("ctrl+a");
    type(file.string());
    for (const char* button : {"button:Open", "button:Save"}) {
        if (shows({window, button})) {
            click({window, button});
            wait_gone({window});
            return;
        }
    }
    FAIL("the chooser has no button to answer it with");
}

void AppWindow::drop_file(const fs::path& file, const Path& path)
{
    const auto step = Evidence::of_this_test().step("drop " + file.string() + " on " + words(path));
    desktop_->drop_file(file, part(path).centre());
    handled();
}

Desktop::Window AppWindow::find_window(const std::string& title) const
{
    Desktop::Window found;
    wait_until("a window titled \"" + title + '"', [&] {
        for (const auto& window : desktop_->windows()) {
            if (window.title == title) {
                found = window;
                return true;
            }
        }
        return false;
    });
    return found;
}

void AppWindow::close_window(const std::string& title)
{
    const auto step = Evidence::of_this_test().step("close \"" + title + '"');
    desktop_->ask_to_close(find_window(title).id);
    handled();
}

void AppWindow::move_window(const std::string& title, Point to)
{
    desktop_->move_window(find_window(title).id, to);
    handled();
}

void AppWindow::resize_window(const std::string& title, Point size)
{
    desktop_->resize_window(find_window(title).id, size);
    handled();
}

std::string AppWindow::opened_outside() const
{
    std::ifstream in(folder_.path() / "opened");
    std::ostringstream all;
    all << in.rdbuf();
    return all.str();
}

} // namespace evenflow::test::ui
