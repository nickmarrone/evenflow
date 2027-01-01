// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/shared_beat.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace evenflow::engine {

class Transport;

// Tempo sync (SYNC-19 to 23): shares a tempo and the beat with the other programs and gear on
// the local network that speak Link, by its library (ADR 0025). Off at first; nothing goes to
// the network, and no thread is there for it, until it is on.
class TempoSync {
public:
    TempoSync();
    TempoSync(const TempoSync&) = delete;
    TempoSync& operator=(const TempoSync&) = delete;
    TempoSync(TempoSync&&) = delete;
    TempoSync& operator=(TempoSync&&) = delete;
    ~TempoSync();

    // ---- UI thread ----------------------------------------------------------

    // `tempo` is the Project's, which it begins with. Where there are others, theirs is taken.
    // `plays`: whether the Transport does.
    void switch_on(Tempo tempo, bool plays);
    void switch_off();
    [[nodiscard]] bool on() const noexcept;
    // How many others there are; 0 while it is off.
    [[nodiscard]] std::size_t others() const noexcept;

    // Passes on Play and Stop in both directions (SYNC-21).
    void start_and_stop_together(bool together) noexcept;
    [[nodiscard]] bool starts_and_stops_together() const noexcept { return together_.load(); }
    // How long the shared bars are, from 1 to most_beats; none for the Project's bar (SYNC-20).
    static constexpr int most_beats = 32;
    void set_quantum(std::optional<int> beats) noexcept;
    [[nodiscard]] std::optional<int> quantum() const noexcept;

    // How long after its time a sound is heard.
    void set_latency(double seconds) noexcept { latency_.store(seconds); }

    // The tempo that one of the others has set last, since this was switched on; and how many
    // times any has.
    struct Given {
        Tempo tempo;
        std::uint32_t times = 0;
    };
    [[nodiscard]] std::optional<Given> given() const noexcept;

    // ---- Audio thread -------------------------------------------------------

    // Before the transport takes a block: where the beat is when its first sample is heard, or
    // null while this is off. `bar` is the Project's.
    [[nodiscard]] const SharedBeat* hear(std::uint32_t frames, std::uint32_t sample_rate,
                                         Tick bar) noexcept EVENFLOW_REALTIME;
    // After it did, if hear() gave something: tells the others what it has for them.
    void tell(const Transport& transport) noexcept EVENFLOW_REALTIME;
    // The time at which the block is heard that hear() was last asked about, for tests.
    [[nodiscard]] std::chrono::microseconds heard_at() const noexcept { return heard_at_; }

private:
    struct Shared;

    std::unique_ptr<Shared> shared_; // from the first time it is on
    std::atomic<Shared*> in_use_{nullptr}; // while it is on
    std::atomic<bool> together_{false};
    std::atomic<int> quantum_{0}; // 0 for the Project's bar
    std::atomic<double> latency_{0.0};
    std::atomic<std::int32_t> began_tempo_{0}; // what it was switched on with, in hundredths
    std::atomic<std::int32_t> given_tempo_{0};
    std::atomic<std::uint32_t> times_given_{0};

    // Audio thread.
    bool heard_ = false; // since it is on
    double samples_ = 0.0;
    std::uint32_t sample_rate_ = 0;
    std::chrono::microseconds heard_at_{};
    double quarters_ = 4.0; // of a shared bar
    SharedBeat beat_;
    std::int32_t own_tempo_ = 0;   // what was told last, in hundredths
    std::int32_t known_tempo_ = 0; // and what the block before had
    bool ran_ = false;
    bool others_play_ = false;
    bool was_together_ = false;
};

} // namespace evenflow::engine
