// SPDX-License-Identifier: AGPL-3.0-or-later

#include "vcv_harness.hpp"

#include <evenflow/engine/cv.hpp>

#include <dlfcn.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>

namespace evenflow::test::vcv {

namespace fs = std::filesystem;
using std::chrono::milliseconds;
using support::write_file;

namespace {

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

bool libjack_is_pipewires()
{
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(&jack_client_open), &info) == 0 || info.dli_fname == nullptr) {
        return false;
    }
    return std::string(info.dli_fname).find("pipewire") != std::string::npos;
}

} // namespace

PrivatePipeWire::PrivatePipeWire(Pace pace)
{
    if (!libjack_is_pipewires()) {
        throw Unavailable(
            "the test runner does not use PipeWire's libjack (run it through pw-jack)");
    }
    daemon_ = std::make_unique<support::PipeWireDaemon>(pace);

    // The test process itself reaches the daemon the same way, until this goes.
    for (const std::string& entry : daemon_->client_environment()) {
        const std::string name = entry.substr(0, entry.find('='));
        const char* old = std::getenv(name.c_str());
        saved_environment_.emplace_back(name, old == nullptr ? std::nullopt
                                                             : std::optional<std::string>(old));
        ::setenv(name.c_str(), entry.substr(entry.find('=') + 1).c_str(), 1);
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
    daemon_.reset();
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
        || folder.parent_path().filename().string().rfind("evenflow-rack-", 0) != 0) {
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

namespace {

double volts_of(float sample)
{
    return static_cast<double>(sample) * engine::default_cv_span_volts;
}

} // namespace

// Between the client and the engine. What the audio thread keeps is in memory
// given beforehand, and counted by an atomic the test reads first.
class AppSide::Tap final : public engine::AudioCallback {
public:
    Tap(engine::Engine& engine, std::uint32_t channels, const Watched& watched)
        : latest(channels), recorded(channels), engine_(engine)
    {
        for (const std::uint32_t c : watched.inputs) {
            inputs.push_back(std::make_unique<Watch>(c));
        }
        for (const std::uint32_t c : watched.outputs) {
            outputs.push_back(std::make_unique<Watch>(c));
        }
    }

    struct Watch {
        explicit Watch(std::uint32_t channel_) : channel(channel_), kept(max_changes) {}

        void follow(const float* samples, std::uint32_t count, std::uint64_t first) noexcept
        {
            for (std::uint32_t n = 0; n < count; ++n) {
                const std::size_t used = changes.load(std::memory_order_relaxed);
                if (samples[n] != last && used < kept.size()) {
                    kept[used] = {first + n, volts_of(samples[n])};
                    changes.store(used + 1, std::memory_order_release);
                    last = samples[n];
                }
            }
        }
        [[nodiscard]] std::vector<Change> so_far() const
        {
            const auto used = static_cast<std::ptrdiff_t>(changes.load(std::memory_order_acquire));
            return {kept.begin(), kept.begin() + used};
        }

        std::uint32_t channel;
        std::vector<Change> kept;
        std::atomic<std::size_t> changes{0};
        float last = 0.0f;
    };

    void prepare(const engine::AudioFormat& format) override { engine_.prepare(format); }
    void process(const engine::AudioBlock& block) noexcept override
    {
        const std::uint64_t first = frames.load(std::memory_order_relaxed);
        if (block.frames > 0) {
            for (std::size_t c = 0; c < latest.size(); ++c) {
                latest[c].store(block.inputs[c][block.frames - 1], std::memory_order_relaxed);
            }
        }
        for (const auto& watch : inputs) {
            watch->follow(block.inputs[watch->channel], block.frames, first);
        }
        if (recording.load(std::memory_order_acquire)) {
            const std::size_t done = recorded_frames.load(std::memory_order_relaxed);
            const std::size_t count =
                std::min<std::size_t>(block.frames, recorded.front().size() - done);
            for (std::size_t c = 0; c < recorded.size(); ++c) {
                std::copy_n(block.inputs[c], count, recorded[c].data() + done);
            }
            recorded_frames.store(done + count, std::memory_order_release);
        }
        engine_.process(block);
        for (const auto& watch : outputs) {
            watch->follow(block.outputs[watch->channel], block.frames, first);
        }
        frames.store(first + block.frames, std::memory_order_release);
    }
    void release() noexcept override { engine_.release(); }

    std::vector<std::atomic<float>> latest;
    std::atomic<std::uint64_t> frames{0};
    std::vector<std::vector<float>> recorded;
    std::atomic<bool> recording{false};
    std::atomic<std::size_t> recorded_frames{0};
    std::vector<std::unique_ptr<Watch>> inputs;
    std::vector<std::unique_ptr<Watch>> outputs;

    static std::vector<Change> changes_of(const std::vector<std::unique_ptr<Watch>>& watches,
                                          std::uint32_t channel)
    {
        for (const auto& watch : watches) {
            if (watch->channel == channel) {
                return watch->so_far();
            }
        }
        throw HarnessError("channel " + std::to_string(channel) + " is not watched");
    }

private:
    engine::Engine& engine_;
};

AppSide::AppSide(std::uint32_t channels, Watched watched)
    : channels_(channels), tap_(std::make_unique<Tap>(engine_, channels, watched))
{
    app::JackClientOptions options;
    options.client_name = client_name;
    options.output_names.clear();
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

double AppSide::read_volts(std::uint32_t channel) const
{
    return volts_of(tap_->latest.at(channel).load(std::memory_order_relaxed));
}

bool AppSide::wait_for_volts(std::uint32_t channel, double volts, double tolerance,
                             milliseconds timeout) const
{
    return wait_until([&] { return std::fabs(read_volts(channel) - volts) <= tolerance; }, timeout);
}

std::uint64_t AppSide::frames() const noexcept
{
    return tap_->frames.load(std::memory_order_acquire);
}

bool AppSide::wait_frames(std::uint64_t count, milliseconds timeout) const
{
    const std::uint64_t until = frames() + count;
    return wait_until([&] { return frames() >= until; }, timeout);
}

void AppSide::record(std::size_t count)
{
    if (tap_->recording.load(std::memory_order_relaxed)) {
        throw HarnessError("record() is for once only");
    }
    for (auto& channel : tap_->recorded) {
        channel.assign(count, 0.0f);
    }
    tap_->recording.store(true, std::memory_order_release);
}

bool AppSide::wait_recorded(milliseconds timeout) const
{
    const std::size_t count = tap_->recorded.front().size();
    return wait_until(
        [&] { return tap_->recorded_frames.load(std::memory_order_acquire) == count; }, timeout);
}

const std::vector<float>& AppSide::recorded(std::uint32_t channel) const
{
    return tap_->recorded.at(channel);
}

std::vector<AppSide::Change> AppSide::input_changes(std::uint32_t channel) const
{
    return Tap::changes_of(tap_->inputs, channel);
}

std::vector<AppSide::Change> AppSide::output_changes(std::uint32_t channel) const
{
    return Tap::changes_of(tap_->outputs, channel);
}

} // namespace evenflow::test::vcv
