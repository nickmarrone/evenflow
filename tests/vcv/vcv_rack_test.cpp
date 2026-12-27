// SPDX-License-Identifier: AGPL-3.0-or-later

// The VCV Rack tests (TEST-3). They run only on a local Linux machine that has
// VCV Rack, PipeWire and pw-jack, and skip, with the reason, anywhere else.
// They start real processes, so CTest runs them as their own serial test
// (`ctest --preset debug -L vcv`), through pw-jack. See vcv_harness.hpp.

#include "vcv_rig.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

namespace {

namespace engine = evenflow::engine;
using namespace evenflow::test::vcv;
using std::chrono::seconds;
using evenflow::test::set_cv_outputs;

constexpr const char* loopback_patch = "dc_loopback.json";
constexpr std::uint32_t loopback_channels = 8;

// A CV level device on each of two CV outputs, "Pitch" on output channel 2 and
// "Mod" on channel 3 (10 V span).
class Levels {
public:
    explicit Levels(engine::Engine& engine)
        : engine_(engine), project_(folder_.path(), 1), track_(project_.add_audio_track("Audio")),
          pitch_(project_.add_device(track_, engine::CvLevelDevice{.output = "Pitch"})),
          mod_(project_.add_device(track_, engine::CvLevelDevice{.output = "Mod"}))
    {
        set_cv_outputs(engine_, {{"Pitch", 2}, {"Mod", 3}});
        engine_.update(project_);
    }

    void send(double pitch_volts, double mod_volts)
    {
        project_.set_device(track_, pitch_, &engine::CvLevelDevice::level_volts, pitch_volts);
        project_.set_device(track_, mod_, &engine::CvLevelDevice::level_volts, mod_volts);
        engine_.update(project_);
    }

private:
    engine::Engine& engine_;
    TempFolder folder_{"project"};
    engine::Project project_;
    engine::TrackId track_;
    engine::DeviceId pitch_;
    engine::DeviceId mod_;
};

} // namespace

TEST_CASE("Rack refuses any user folder that is not a fresh temporary one", "[vcv][TEST-3]")
{
    const auto real = users_rack_folder();
    CHECK_THROWS_AS(require_fresh_rack_folder(real), HarnessError);
    CHECK_THROWS_AS(require_fresh_rack_folder(real.parent_path()), HarnessError);
    CHECK_THROWS_AS(require_fresh_rack_folder(std::filesystem::temp_directory_path()),
                    HarnessError);
    CHECK_THROWS_AS(require_fresh_rack_folder("/nonexistent/evenflow-rack-x/user"),
                    HarnessError);

    const TempFolder made("rack");
    std::filesystem::create_directories(made.path() / "user");
    CHECK_NOTHROW(require_fresh_rack_folder(made.path() / "user"));
    // A temporary folder of another name is not ours to give Rack.
    const TempFolder other("pw");
    std::filesystem::create_directories(other.path() / "user");
    CHECK_THROWS_AS(require_fresh_rack_folder(other.path() / "user"), HarnessError);
}

TEST_CASE("The private PipeWire has no hardware and no other client", "[vcv][TEST-3]")
{
    try {
        PrivatePipeWire daemon;
        CHECK(daemon.probe().physical_ports().empty());
        CHECK(daemon.probe().ports().empty());
        CHECK(daemon.runtime_folder().string().find("evenflow-pw-") != std::string::npos);
    } catch (const Unavailable& reason) {
        SKIP(reason.what());
    }
}

TEST_CASE("Rack starts, links to the app and stops, and the user's Rack folder is untouched",
          "[vcv][TEST-3]")
{
    const auto before = fingerprint_of(users_rack_folder());
    try {
        {
            Rig rig(loopback_patch, loopback_channels);
            // Only our client and Rack's are in the graph, none of them hardware.
            const auto clients = rig.daemon.probe().clients();
            CHECK(clients.count(rig.app.name()) == 1);
            CHECK(rig.daemon.probe().physical_ports().empty());
            // Rack ran in the folder made for it.
            CHECK(rig.rack.user_folder().string().find("evenflow-rack-") != std::string::npos);
            CHECK(rig.rack.stop());
            CHECK(rig.rack.process().exit_code() == 0);
        }
    } catch (const Unavailable& reason) {
        SKIP(reason.what());
    }
    CHECK(fingerprint_of(users_rack_folder()) == before);
}

TEST_CASE("A DC level sent from the app is read back from Rack", "[vcv][TEST-3]")
{
    try {
        Rig rig(loopback_patch, loopback_channels);
        Levels levels(rig.app.engine());
        // Levels of both signs, each different from the one before, and from
        // the 0 V the inputs start at, so a stale value cannot pass. Channel 3
        // (Pitch) comes back as sent; channel 4 (Mod) through Rack's 0.5 gain.
        const struct {
            double pitch;
            double mod;
        } sent[] = {{2.5, -4.0}, {-3.25, 6.0}, {7.5, -1.5}, {-9.0, 3.0}, {1.0, 8.0}};
        for (const auto& level : sent) {
            levels.send(level.pitch, level.mod);
            const bool pitch_came_back =
                rig.app.wait_for_volts(2, level.pitch, 0.001, seconds(10));
            const bool mod_came_back =
                rig.app.wait_for_volts(3, level.mod * 0.5, 0.001, seconds(10));
            INFO("sent " << level.pitch << " V and " << level.mod << " V; read "
                         << rig.app.read_volts(2) << " V and " << rig.app.read_volts(3) << " V\n"
                         << rig.rack.log_tail());
            CHECK(pitch_came_back);
            CHECK(mod_came_back);
        }
        // Back to 0 V.
        levels.send(0.0, 0.0);
        CHECK(rig.app.wait_for_volts(2, 0.0, 0.001, seconds(10)));
        CHECK(rig.rack.stop());
    } catch (const Unavailable& reason) {
        SKIP(reason.what());
    }
}
