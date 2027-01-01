// SPDX-License-Identifier: AGPL-3.0-or-later

#include "private_pipewire.hpp"

#include <chrono>
#include <string_view>

namespace evenflow::test::support {

namespace fs = std::filesystem;

namespace {

// Everything PipeWire's daemon gets: a dummy driver (DRIVER_PACE is replaced by
// its pace), and only the modules that clients need to connect and make ports. No ALSA, no device, no session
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
        DRIVER_PACE
      }
    }
]
)";

// What its JACK clients load. As PipeWire's own jack.conf, but without the module that asks for
// real-time priority: that one asks the computer's RealtimeKit, which is none of a test's
// business, and before PipeWire 1.2.7 it frees what a new thread still reads when the thread
// is stopped at once, as jack_client_open() does. On a busy machine that crashed about one
// app in ninety, since the tests of the window overwrite memory that is freed.
constexpr const char* client_config = R"(context.properties = {
    support.dbus = false
}
context.spa-libs = {
    support.* = support/libspa-support
}
context.modules = [
    { name = libpipewire-module-protocol-native }
    { name = libpipewire-module-client-node }
    { name = libpipewire-module-metadata }
]
jack.properties = {
}
)";

std::string config_for(Pace pace)
{
    static constexpr std::string_view place = "DRIVER_PACE";
    std::string config = private_config;
    config.replace(config.find(place), place.size(),
                   pace == Pace::unbounded ? "node.freewheel = true" : "");
    return config;
}

} // namespace

PipeWireDaemon::PipeWireDaemon(Pace pace, ClientPriority priority)
{
    const auto pipewire = find_in_path("pipewire");
    const auto pw_jack = find_in_path("pw-jack");
    if (!pipewire) {
        throw Unavailable("pipewire is not installed");
    }
    if (!pw_jack) {
        throw Unavailable("pw-jack is not installed");
    }
    pw_jack_ = *pw_jack;

    const fs::path socket = runtime_.path() / "pipewire-0";
    const fs::path config_home = runtime_.path() / "config";
    fs::create_directories(config_home);
    write_file(runtime_.path() / "pipewire.conf", config_for(pace));

    const fs::path clients = runtime_.path() / "clients";
    fs::create_directories(clients);
    write_file(clients / "jack.conf", client_config);

    environment_ = clean_environment();
    if (priority == ClientPriority::ordinary) {
        environment_.push_back("PIPEWIRE_CONFIG_DIR=" + clients.string());
    }
    environment_.push_back("XDG_RUNTIME_DIR=" + runtime_.path().string());
    environment_.push_back("PIPEWIRE_RUNTIME_DIR=" + runtime_.path().string());
    environment_.push_back("PIPEWIRE_REMOTE=" + socket.string());
    environment_.push_back("XDG_CONFIG_HOME=" + config_home.string());
    environment_.push_back("PULSE_SERVER=unix:" + (runtime_.path() / "no-pulse").string());

    process_ = std::make_unique<ChildProcess>(
        ChildProcess::Spec{.program = *pipewire,
                           .args = {"-c", (runtime_.path() / "pipewire.conf").string()},
                           .working_folder = runtime_.path(),
                           .environment = environment_,
                           .log = runtime_.path() / "pipewire.log",
                           .hold_stdin = false});
    if (!wait_until([&] { return fs::exists(socket) || !process_->running(); },
                    std::chrono::seconds(10))
        || !process_->running()) {
        throw HarnessError("the private PipeWire did not start: " + process_->log_tail());
    }
}

} // namespace evenflow::test::support
