// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A running private daemon, the app's JACK client and Rack with one of the
// fixed patches, linked: what each VCV Rack test plays on.

#include "vcv_harness.hpp"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

#ifndef EVENFLOW_VCV_PATCHES
#error "EVENFLOW_VCV_PATCHES must name the folder of the fixed patches"
#endif

namespace evenflow::test::vcv {

struct Rig {
    // `channels` is how many Rack's audio module has in that patch.
    Rig(const std::string& patch, std::uint32_t channels, AppSide::Watched watched = {},
        Pace pace = Pace::real_time)
        : rack_folder(find_rack_folder()), daemon(pace), app(channels, std::move(watched)),
          rack(daemon, rack_folder, std::filesystem::path(EVENFLOW_VCV_PATCHES) / patch)
    {
        daemon.require_no_hardware();
        // Rack's audio module picks our client as its device and links itself
        // to our ports; wait for the links, never for a fixed time.
        const bool linked = wait_until(
            [&] {
                for (std::uint32_t c = 1; c <= channels; ++c) {
                    const std::string number = std::to_string(c);
                    if (daemon.probe().connections(app.name() + ":Out " + number).empty()
                        || daemon.probe().connections(app.name() + ":In " + number).empty()) {
                        return false;
                    }
                }
                return true;
            },
            std::chrono::seconds(30));
        INFO(rack.log_tail());
        std::string ports;
        for (const auto& port : daemon.probe().ports()) {
            ports += port + "\n";
        }
        INFO("ports:\n" << ports);
        REQUIRE(rack.process().running());
        REQUIRE(linked);
        daemon.require_no_hardware();
    }

    std::filesystem::path rack_folder;
    PrivatePipeWire daemon;
    AppSide app;
    RackProcess rack;
};

} // namespace evenflow::test::vcv
