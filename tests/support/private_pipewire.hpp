// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A PipeWire daemon of the test's own, with a dummy driver and nothing else: no
// ALSA, no session manager, no device. What a test starts with its environment
// reaches that daemon, and never the session or the hardware of whoever runs it.
// Linux only.

#include "processes.hpp"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::test::support {

// How fast the private daemon runs its clients: frame by frame they do the same.
enum class Pace {
    real_time,
    unbounded, // each block as soon as every client is done with the last
};

// Whether its JACK clients ask the computer for real-time priority, as they do outside of
// tests. Only what judges time needs it, where PipeWire is 1.2.7 or newer: see client_config.
enum class ClientPriority {
    ordinary,
    real_time,
};

class PipeWireDaemon {
public:
    // Returns once the daemon listens. Throws Unavailable if pipewire or pw-jack
    // is not there.
    explicit PipeWireDaemon(Pace pace = Pace::real_time,
                            ClientPriority priority = ClientPriority::ordinary);

    // The whole environment of a client of this daemon's, without the folders and
    // the screen of the user's.
    [[nodiscard]] const std::vector<std::string>& client_environment() const noexcept
    {
        return environment_;
    }
    [[nodiscard]] const std::filesystem::path& runtime_folder() const noexcept
    {
        return runtime_.path();
    }
    // Runs a JACK client on PipeWire's libjack.
    [[nodiscard]] const std::filesystem::path& pw_jack() const noexcept { return pw_jack_; }
    [[nodiscard]] std::string log_tail(std::size_t bytes = 1500) const
    {
        return process_->log_tail(bytes);
    }

private:
    TempFolder runtime_{"pw"};
    std::vector<std::string> environment_;
    std::filesystem::path pw_jack_;
    std::unique_ptr<ChildProcess> process_;
};

} // namespace evenflow::test::support
