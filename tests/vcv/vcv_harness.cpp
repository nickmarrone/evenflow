// SPDX-License-Identifier: AGPL-3.0-or-later

#include "vcv_harness.hpp"

#include <evenflow/engine/cv.hpp>

#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <thread>

extern char** environ;

namespace evenflow::test::vcv {

namespace fs = std::filesystem;
using std::chrono::milliseconds;

bool wait_until(const std::function<bool()>& condition, milliseconds timeout)
{
    const auto deadline = Clock::now() + timeout;
    for (;;) {
        if (condition()) {
            return true;
        }
        if (Clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(milliseconds(5));
    }
}

namespace {

std::optional<fs::path> find_in_path(const std::string& name)
{
    const char* path = std::getenv("PATH");
    if (path == nullptr) {
        return std::nullopt;
    }
    std::istringstream stream(path);
    std::string folder;
    while (std::getline(stream, folder, ':')) {
        if (folder.empty()) {
            continue;
        }
        const fs::path candidate = fs::path(folder) / name;
        if (::access(candidate.c_str(), X_OK) == 0 && fs::is_regular_file(candidate)) {
            return candidate;
        }
    }
    return std::nullopt;
}

void write_file(const fs::path& path, const std::string& text)
{
    std::ofstream out(path);
    out << text;
    if (!out) {
        throw HarnessError("cannot write " + path.string());
    }
}

fs::path canonical_or_self(const fs::path& path)
{
    std::error_code error;
    const fs::path result = fs::weakly_canonical(path, error);
    return error ? path : result;
}

bool is_inside(const fs::path& folder, const fs::path& parent)
{
    const fs::path f = canonical_or_self(folder);
    const fs::path p = canonical_or_self(parent);
    const auto mismatch = std::mismatch(p.begin(), p.end(), f.begin(), f.end());
    return mismatch.first == p.end();
}

} // namespace

// ---- TempFolder ---------------------------------------------------------------

TempFolder::TempFolder(const std::string& kind)
{
    std::string pattern = (fs::temp_directory_path() / ("evenflow-vcv-" + kind + "-XXXXXX")).string();
    if (::mkdtemp(pattern.data()) == nullptr) {
        throw HarnessError("cannot make a temporary folder");
    }
    path_ = pattern;
}

TempFolder::~TempFolder()
{
    std::error_code error;
    fs::remove_all(path_, error);
}

// ---- ChildProcess -------------------------------------------------------------

ChildProcess::ChildProcess(const Spec& spec) : log_(spec.log)
{
    std::vector<std::string> args_storage{spec.program.string()};
    args_storage.insert(args_storage.end(), spec.args.begin(), spec.args.end());
    std::vector<char*> argv;
    for (auto& arg : args_storage) {
        argv.push_back(arg.data());
    }
    argv.push_back(nullptr);
    std::vector<std::string> env_storage = spec.environment;
    std::vector<char*> envp;
    for (auto& entry : env_storage) {
        envp.push_back(entry.data());
    }
    envp.push_back(nullptr);

    const int log_fd = ::open(spec.log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (log_fd < 0) {
        throw HarnessError("cannot open " + spec.log.string());
    }
    int pipe_fds[2] = {-1, -1};
    if (spec.hold_stdin && ::pipe2(pipe_fds, O_CLOEXEC) != 0) {
        ::close(log_fd);
        throw HarnessError("cannot make a pipe");
    }
    const int null_fd = spec.hold_stdin ? -1 : ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    const int stdin_source = spec.hold_stdin ? pipe_fds[0] : null_fd;
    const pid_t parent = ::getpid();
    const std::string folder = spec.working_folder.string();

    pid_ = ::fork();
    if (pid_ == 0) {
        // Only calls that are safe between fork and exec.
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (::getppid() != parent) {
            ::_exit(126);
        }
        if (::dup2(stdin_source, 0) < 0 || ::dup2(log_fd, 1) < 0 || ::dup2(log_fd, 2) < 0) {
            ::_exit(126);
        }
        if (!folder.empty() && ::chdir(folder.c_str()) != 0) {
            ::_exit(126);
        }
        ::execve(argv[0], argv.data(), envp.data());
        ::_exit(127);
    }
    ::close(log_fd);
    if (null_fd >= 0) {
        ::close(null_fd);
    }
    if (spec.hold_stdin) {
        ::close(pipe_fds[0]);
        stdin_fd_ = pipe_fds[1];
    }
    if (pid_ < 0) {
        close_stdin();
        throw HarnessError("fork failed");
    }
}

ChildProcess::~ChildProcess()
{
    kill_now();
    close_stdin();
}

bool ChildProcess::running()
{
    if (exit_code_) {
        return false;
    }
    int status = 0;
    const pid_t done = ::waitpid(pid_, &status, WNOHANG);
    if (done == pid_) {
        exit_code_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        return false;
    }
    return true;
}

void ChildProcess::close_stdin()
{
    if (stdin_fd_ >= 0) {
        ::close(stdin_fd_);
        stdin_fd_ = -1;
    }
}

bool ChildProcess::wait_for_exit(milliseconds timeout)
{
    return wait_until([this] { return !running(); }, timeout);
}

void ChildProcess::kill_now()
{
    if (pid_ > 0 && running()) {
        ::kill(pid_, SIGKILL);
        int status = 0;
        ::waitpid(pid_, &status, 0);
        exit_code_ = 128 + SIGKILL;
    }
}

std::string ChildProcess::log_tail(std::size_t bytes) const
{
    std::ifstream in(log_, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    const std::string text = all.str();
    return text.size() > bytes ? text.substr(text.size() - bytes) : text;
}

// ---- GraphProbe ---------------------------------------------------------------

GraphProbe::GraphProbe()
    : client_(jack_client_open("evenflow-vcv-probe", JackNoStartServer, nullptr))
{
    if (client_ == nullptr) {
        throw Unavailable("no JACK server is reachable");
    }
}

GraphProbe::~GraphProbe()
{
    if (client_ != nullptr) {
        jack_client_close(client_);
    }
}

namespace {

std::set<std::string> list_ports(jack_client_t* client, unsigned long flags)
{
    std::set<std::string> names;
    const char** ports = jack_get_ports(client, nullptr, nullptr, flags);
    if (ports != nullptr) {
        for (const char** port = ports; *port != nullptr; ++port) {
            names.insert(*port);
        }
        jack_free(static_cast<void*>(ports));
    }
    return names;
}

} // namespace

std::set<std::string> GraphProbe::ports() const
{
    return list_ports(client_, 0);
}

std::set<std::string> GraphProbe::physical_ports() const
{
    return list_ports(client_, JackPortIsPhysical);
}

std::set<std::string> GraphProbe::connections(const std::string& port) const
{
    std::set<std::string> names;
    jack_port_t* handle = jack_port_by_name(client_, port.c_str());
    if (handle == nullptr) {
        return names;
    }
    const char** ports = jack_port_get_all_connections(client_, handle);
    if (ports != nullptr) {
        for (const char** p = ports; *p != nullptr; ++p) {
            names.insert(*p);
        }
        jack_free(static_cast<void*>(ports));
    }
    return names;
}

std::set<std::string> GraphProbe::clients() const
{
    std::set<std::string> names;
    for (const std::string& port : ports()) {
        names.insert(port.substr(0, port.find(':')));
    }
    return names;
}

// ---- PrivatePipeWire ----------------------------------------------------------

namespace {

// Everything PipeWire's daemon gets: a dummy driver, and only the modules that
// clients need to connect and make ports. No ALSA, no device, no session
// manager, nothing that could reach hardware.
constexpr const char* private_config = R"(context.properties = {
    core.daemon = true
    core.name = pipewire-0
    default.clock.rate = 48000
    default.clock.quantum = 256
    default.clock.min-quantum = 32
    default.clock.max-quantum = 2048
    link.max-buffers = 16
    support.dbus = false
}
context.spa-libs = {
    support.* = support/libspa-support
    audio.convert.* = audioconvert/libspa-audioconvert
    audio.adapt = audioconvert/libspa-audioconvert
}
context.modules = [
    { name = libpipewire-module-protocol-native }
    { name = libpipewire-module-access }
    { name = libpipewire-module-metadata }
    { name = libpipewire-module-spa-node-factory }
    { name = libpipewire-module-client-node }
    { name = libpipewire-module-client-device }
    { name = libpipewire-module-adapter }
    { name = libpipewire-module-link-factory }
]
context.objects = [
    { factory = metadata args = { metadata.name = default } }
    { factory = spa-node-factory
      args = {
        factory.name = support.node.driver
        node.name = Dummy-Driver
        node.group = pipewire.dummy
        priority.driver = 20000
      }
    }
]
)";

// The variables that decide which sound server, device or folder a program
// uses; the children get none of the user's.
bool is_dropped_variable(const std::string& entry)
{
    static const char* const prefixes[] = {"PIPEWIRE_", "XDG_", "JACK_", "PULSE_", "ALSA_",
                                           "HOME=",     "DISPLAY=", "WAYLAND_DISPLAY=",
                                           "DBUS_",     "LD_PRELOAD="};
    return std::any_of(std::begin(prefixes), std::end(prefixes), [&](const char* prefix) {
        return entry.rfind(prefix, 0) == 0;
    });
}

std::vector<std::string> base_environment()
{
    std::vector<std::string> result;
    for (char** e = environ; *e != nullptr; ++e) {
        if (!is_dropped_variable(*e)) {
            result.emplace_back(*e);
        }
    }
    return result;
}

bool libjack_is_pipewires()
{
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(&jack_client_open), &info) == 0 || info.dli_fname == nullptr) {
        return false;
    }
    return std::string(info.dli_fname).find("pipewire") != std::string::npos;
}

} // namespace

PrivatePipeWire::PrivatePipeWire() : runtime_("pw")
{
    const auto pipewire = find_in_path("pipewire");
    const auto pw_jack = find_in_path("pw-jack");
    if (!pipewire) {
        throw Unavailable("pipewire is not installed");
    }
    if (!pw_jack) {
        throw Unavailable("pw-jack is not installed");
    }
    if (!libjack_is_pipewires()) {
        throw Unavailable(
            "the test runner does not use PipeWire's libjack (run it through pw-jack)");
    }
    pw_jack_ = *pw_jack;

    const fs::path socket = runtime_.path() / "pipewire-0";
    const fs::path config_home = runtime_.path() / "config";
    fs::create_directories(config_home);
    write_file(runtime_.path() / "pipewire.conf", private_config);

    environment_ = base_environment();
    environment_.push_back("XDG_RUNTIME_DIR=" + runtime_.path().string());
    environment_.push_back("PIPEWIRE_RUNTIME_DIR=" + runtime_.path().string());
    environment_.push_back("PIPEWIRE_REMOTE=" + socket.string());
    environment_.push_back("XDG_CONFIG_HOME=" + config_home.string());
    environment_.push_back("PULSE_SERVER=unix:" + (runtime_.path() / "no-pulse").string());

    daemon_ = std::make_unique<ChildProcess>(ChildProcess::Spec{
        .program = *pipewire,
        .args = {"-c", (runtime_.path() / "pipewire.conf").string()},
        .working_folder = runtime_.path(),
        .environment = environment_,
        .log = runtime_.path() / "pipewire.log",
        .hold_stdin = false});

    // The test process itself reaches the daemon the same way, until this goes.
    for (const std::string& entry : environment_) {
        const std::string name = entry.substr(0, entry.find('='));
        const char* old = std::getenv(name.c_str());
        saved_environment_.emplace_back(name, old == nullptr ? std::nullopt
                                                             : std::optional<std::string>(old));
        ::setenv(name.c_str(), entry.substr(entry.find('=') + 1).c_str(), 1);
    }

    if (!wait_until([&] { return fs::exists(socket) || !daemon_->running(); },
                    std::chrono::seconds(10))
        || !daemon_->running()) {
        throw HarnessError("the private PipeWire did not start: " + daemon_->log_tail());
    }
    // Connect (retrying while it comes up), then check what we reached.
    const bool connected = wait_until(
        [&] {
            try {
                probe_ = std::make_unique<GraphProbe>();
                return true;
            } catch (const Unavailable&) {
                return false;
            }
        },
        std::chrono::seconds(10));
    if (!connected) {
        throw HarnessError("no client could connect to the private PipeWire: "
                           + daemon_->log_tail());
    }
    require_no_hardware();
    if (!probe_->ports().empty()) {
        throw HarnessError("the graph is not the private daemon's: it has ports before any "
                           "client of ours started");
    }
}

PrivatePipeWire::~PrivatePipeWire()
{
    probe_.reset();
    if (daemon_) {
        daemon_->kill_now();
    }
    for (auto it = saved_environment_.rbegin(); it != saved_environment_.rend(); ++it) {
        if (it->second) {
            ::setenv(it->first.c_str(), it->second->c_str(), 1);
        } else {
            ::unsetenv(it->first.c_str());
        }
    }
}

void PrivatePipeWire::require_no_hardware() const
{
    const auto physical = probe_->physical_ports();
    if (!physical.empty()) {
        throw HarnessError("the JACK graph has " + std::to_string(physical.size())
                           + " hardware port(s); refusing to go on");
    }
}

// ---- Rack ---------------------------------------------------------------------

fs::path find_rack_folder()
{
    std::vector<fs::path> candidates;
    if (const char* env = std::getenv("EVENFLOW_RACK_DIR"); env != nullptr && *env != '\0') {
        candidates.emplace_back(env);
    }
#ifdef EVENFLOW_VCV_RACK_DIR
    if (std::strlen(EVENFLOW_VCV_RACK_DIR) > 0) {
        candidates.emplace_back(EVENFLOW_VCV_RACK_DIR);
    }
#endif
    if (const char* home = std::getenv("HOME"); home != nullptr) {
        candidates.push_back(fs::path(home) / "bin" / "Rack2Free");
    }
    for (const fs::path& candidate : candidates) {
        if (::access((candidate / "Rack").c_str(), X_OK) == 0) {
            return candidate;
        }
    }
    throw Unavailable("VCV Rack was not found (set EVENFLOW_RACK_DIR to its folder)");
}

fs::path users_rack_folder()
{
    if (const char* data = std::getenv("XDG_DATA_HOME"); data != nullptr && *data != '\0') {
        return fs::path(data) / "Rack2";
    }
    const char* home = std::getenv("HOME");
    return fs::path(home != nullptr ? home : "/nonexistent") / ".local" / "share" / "Rack2";
}

std::string fingerprint_of(const fs::path& folder)
{
    std::error_code error;
    if (!fs::exists(folder, error)) {
        return "absent";
    }
    std::vector<std::string> lines;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied,
                                             error),
         end;
         it != end; it.increment(error)) {
        std::error_code entry_error;
        const auto time = fs::last_write_time(it->path(), entry_error).time_since_epoch().count();
        const auto size = it->is_regular_file(entry_error) ? fs::file_size(it->path(), entry_error) : 0;
        lines.push_back(fs::relative(it->path(), folder).string() + "|" + std::to_string(time) + "|"
                        + std::to_string(size));
    }
    std::sort(lines.begin(), lines.end());
    std::uint64_t hash = 1469598103934665603ULL; // FNV-1a
    for (const std::string& line : lines) {
        for (const char c : line + "\n") {
            hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
        }
    }
    return std::to_string(lines.size()) + ":" + std::to_string(hash);
}

void require_fresh_rack_folder(const fs::path& folder)
{
    std::error_code error;
    if (!fs::is_directory(folder, error)) {
        throw HarnessError("the Rack user folder is not an existing folder");
    }
    if (!is_inside(folder, fs::temp_directory_path())
        || folder.parent_path().filename().string().rfind("evenflow-vcv-rack-", 0) != 0) {
        throw HarnessError("the Rack user folder is not one this harness made");
    }
    if (is_inside(folder, users_rack_folder()) || is_inside(users_rack_folder(), folder)) {
        throw HarnessError("the Rack user folder is the user's own");
    }
}

RackProcess::RackProcess(const PrivatePipeWire& daemon, const fs::path& rack_folder,
                         const fs::path& patch)
    : folder_(std::make_unique<TempFolder>("rack"))
{
    user_ = folder_->path() / "user";
    const fs::path home = folder_->path() / "home";
    fs::create_directories(user_);
    fs::create_directories(home);
    // No update check or network use; nothing else is configured.
    write_file(user_ / "settings.json", R"({"checkVersion": false, "autoCheckUpdates": false})");
    // An ALSA configuration with no cards, so Rack's probe finds no hardware.
    write_file(folder_->path() / "alsa.conf", "");
    require_fresh_rack_folder(user_);
    if (!fs::exists(patch)) {
        throw HarnessError("the patch is missing: " + patch.string());
    }

    std::vector<std::string> env = daemon.client_environment();
    env.push_back("HOME=" + home.string());
    env.push_back("ALSA_CONFIG_PATH=" + (folder_->path() / "alsa.conf").string());
    // Only Rack's own libraries: pw-jack puts PipeWire's libjack before them.
    std::erase_if(env, [](const std::string& entry) {
        return entry.rfind("LD_LIBRARY_PATH=", 0) == 0;
    });
    env.push_back("LD_LIBRARY_PATH=" + rack_folder.string());

    process_ = std::make_unique<ChildProcess>(ChildProcess::Spec{
        .program = daemon.pw_jack(),
        .args = {(rack_folder / "Rack").string(), "-h", "-u", user_.string(), "-s",
                 rack_folder.string(), patch.string()},
        .working_folder = rack_folder,
        .environment = env,
        .log = folder_->path() / "rack.out",
        .hold_stdin = true});
}

RackProcess::~RackProcess()
{
    process_->kill_now();
}

bool RackProcess::stop(milliseconds timeout)
{
    process_->close_stdin();
    if (process_->wait_for_exit(timeout)) {
        return true;
    }
    process_->kill_now();
    return false;
}

std::string RackProcess::log_tail() const
{
    // Rack's own log, without the lines that load graphics.
    std::ifstream in(user_ / "log.txt");
    std::ostringstream kept;
    for (std::string line; std::getline(in, line);) {
        if (line.find("Svg.cpp") == std::string::npos) {
            kept << line << "\n";
        }
    }
    const std::string text = kept.str();
    return (text.size() > 2500 ? text.substr(text.size() - 2500) : text) + "\n--\n"
           + process_->log_tail(600);
}

// ---- AppSide ------------------------------------------------------------------

class AppSide::Tap final : public engine::AudioCallback {
public:
    explicit Tap(engine::Engine& engine) : engine_(engine) {}

    void prepare(const engine::AudioFormat& format) override { engine_.prepare(format); }
    void process(const engine::AudioBlock& block) noexcept override
    {
        for (std::size_t c = 0; c < block.inputs.size() && c < latest.size(); ++c) {
            if (block.frames > 0) {
                latest[c].store(block.inputs[c][block.frames - 1], std::memory_order_relaxed);
            }
        }
        engine_.process(block);
        blocks.fetch_add(1, std::memory_order_relaxed);
    }
    void release() noexcept override { engine_.release(); }

    std::array<std::atomic<float>, AppSide::channels> latest{};
    std::atomic<std::uint64_t> blocks{0};

private:
    engine::Engine& engine_;
};

AppSide::AppSide()
    : project_name_((fs::temp_directory_path() / "evenflow-vcv-project").string()),
      project_(project_name_, 1),
      track_(project_.add_audio_track("Audio")),
      pitch_device_(
          project_.add_device(track_, engine::CvLevelDevice{.output = "Pitch", .level_volts = 0.0})),
      mod_device_(project_.add_device(track_,
                                      engine::CvLevelDevice{.output = "Mod", .level_volts = 0.0}))
{
    engine_.set_cv_outputs({{"Pitch", 2, engine::default_cv_span_volts},
                            {"Mod", 3, engine::default_cv_span_volts}});
    engine_.update(project_);
    tap_ = std::make_unique<Tap>(engine_);
    app::JackClientOptions options;
    options.client_name = client_name;
    for (std::uint32_t c = 1; c <= channels; ++c) {
        options.input_names.push_back("In " + std::to_string(c));
        options.output_names.push_back("Out " + std::to_string(c));
    }
    client_ = std::make_unique<app::JackClient>(*tap_, options);
}

AppSide::~AppSide()
{
    client_.reset();
    tap_.reset();
}

void AppSide::send(double pitch_volts, double mod_volts)
{
    project_.set_device(track_, pitch_device_, &engine::CvLevelDevice::level_volts, pitch_volts);
    project_.set_device(track_, mod_device_, &engine::CvLevelDevice::level_volts, mod_volts);
    engine_.update(project_);
}

double AppSide::read_volts(std::uint32_t channel) const
{
    return static_cast<double>(tap_->latest.at(channel).load(std::memory_order_relaxed))
           * engine::default_cv_span_volts;
}

bool AppSide::wait_for_volts(std::uint32_t channel, double volts, double tolerance,
                             milliseconds timeout) const
{
    return wait_until([&] { return std::fabs(read_volts(channel) - volts) <= tolerance; }, timeout);
}

std::uint64_t AppSide::blocks() const noexcept
{
    return tap_->blocks.load(std::memory_order_relaxed);
}

} // namespace evenflow::test::vcv
