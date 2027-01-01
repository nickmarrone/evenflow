// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// When each track starts and what waits where, so that all that belongs to one moment is heard
// at one moment (LAT-1 to LAT-11). Numbers in, numbers out: it knows no nodes and no sound, and
// the render graph describes itself to it and does what the plan says. All times are in frames.
// Internal.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace evenflow::engine {

// How late sound gets by what it goes through. A Device that is switched off keeps reporting
// its latency, so that nothing else moves, and what it does not add any more is waited instead
// (TRK-3).
struct PathLatency {
    std::size_t reported = 0;
    std::size_t running = 0;

    PathLatency& operator+=(const PathLatency& further) noexcept
    {
        reported += further.reported;
        running += further.running;
        return *this;
    }
};

// The ways that sound, notes and voltages go. Tracks are known by their place in `tracks`.
struct LatencyRouting {
    struct Send {
        std::optional<std::size_t> to{}; // the track, or Main
        bool only_listens = false;     // a sidechain, which is not heard there
        bool closes_loop = false;      // it is as late as the loop makes it (LAT-4)
        PathLatency tap{}; // from where its track starts to where it takes the sound
        // What runs in the chain that it goes to, before the Device that listens.
        std::size_t before_listener = 0;
    };
    // Voltages of a track's devices.
    struct Voltage {
        std::size_t ahead = 0;  // they leave so much before Main's sound (LAT-10)
        bool of_notes = false;  // which may have waited already
        bool at_once = false;   // the sound that they belong to is that much later (HWD-7)
        bool of_sound = false;  // what comes out of the track's chain (REC-42)
    };
    struct Track {
        enum class To : std::uint8_t { main, track, hardware, nowhere };
        To to = To::main;
        std::size_t track = 0; // that it goes into
        std::size_t ahead = 0; // that its hardware output is of Main's sound (LAT-10)
        PathLatency chain{};
        std::int64_t own_delay = 0; // earlier than the others below 0 (TRK-30)
        bool live = false;          // what is played on it is heard (LAT-8)
        bool sounds = true;         // not a MIDI Track without an Instrument
        std::vector<std::size_t> with{}; // whose notes sound in it, or the other way round
        std::optional<std::size_t> port{}; // that its notes go to
        std::vector<Voltage> voltages{};
        std::vector<Send> sends{};
    };
    struct Port {
        std::int64_t offset = 0; // earlier than the audio below 0 (SYNC-3)
        bool used = false;
    };

    PathLatency main{};
    std::vector<Track> tracks{};
    std::vector<Port> ports{};
    // What else has to leave before Main's sound, and by how much.
    std::vector<std::int64_t> early{};
};

struct LatencyPlan {
    struct Send {
        std::size_t arrives = 0; // how late it is where it goes
        std::size_t waits = 0;
    };
    struct Track {
        std::size_t starts = 0;  // how late what goes into its chain is: its clips wait for that
        std::size_t arrives = 0; // how late it is where it goes, but for its own delay
        std::size_t leaves = 0;  // the same with that
        std::size_t waits = 0;   // after its chain
        std::vector<std::size_t> voltages; // how long each of them waits
        std::vector<Send> sends;
    };

    std::size_t total = 0; // how late Main's sound is, and all that leaves with it (LAT-3)
    std::size_t main_starts = 0;
    std::size_t main_waits = 0; // after its chain
    std::vector<Track> tracks;
    std::vector<std::size_t> ports; // how long the messages of each wait

    // How long voltages wait that leave `ahead` of Main's sound, of a track with this delay.
    [[nodiscard]] std::size_t voltage_waits(std::size_t ahead, std::int64_t own_delay) const;
};

// Of what goes round in a circle, one Send at least has to close the loop.
[[nodiscard]] LatencyPlan plan_latency(const LatencyRouting& routing);

} // namespace evenflow::engine
