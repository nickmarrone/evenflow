// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace evenflow::engine {

// From `tick` on the song has this tempo (TMP-1): until the next change, or going evenly to
// that one's in a ramp. The last one has nothing to go to.
struct TempoChange {
    Tick tick = 0;
    Tempo tempo{};
    bool ramps = false;
    friend bool operator==(const TempoChange&, const TempoChange&) = default;
};

// A new bar of this time signature begins at `tick` (TMP-8).
struct SignatureChange {
    Tick tick = 0;
    TimeSignature signature{};
    friend bool operator==(const SignatureChange&, const SignatureChange&) = default;
};

// The latest tick that a change can be at: 100 000 bars of 4/4.
inline constexpr Tick last_tempo_tick = 400'000 * ticks_per_quarter_note;

// Why these cannot be the changes of a Timeline, or nothing: the first is at tick 0, each is
// after the one before, and a time signature is valid.
[[nodiscard]] std::optional<std::string> changes_refusal(std::span<const TempoChange> changes);
[[nodiscard]] std::optional<std::string>
changes_refusal(std::span<const SignatureChange> changes);

// The tempo and the bars of the whole song, as a table that does not change. A ramp is steps
// of a 1/64 note, each at one tempo (TMP-2, ADR 0018).
//
// Cheap to copy. Reading it allocates nothing.
class TempoMap {
public:
    static constexpr Tick step = ticks_per_quarter_note / 16;

    TempoMap() : TempoMap(Tempo{}) {}
    // One tempo, or a list that has no refusal.
    TempoMap(Tempo tempo, const TimeSignature& signature = {}); // NOLINT: a tempo is a map
    TempoMap(std::vector<TempoChange> tempos, std::vector<SignatureChange> signatures);

    [[nodiscard]] const std::vector<TempoChange>& tempos() const noexcept
    {
        return table_->tempos;
    }
    [[nodiscard]] const std::vector<SignatureChange>& signatures() const noexcept
    {
        return table_->signatures;
    }
    // Whether there is more than the first change.
    [[nodiscard]] bool changes_tempo() const noexcept { return table_->tempos.size() > 1; }
    [[nodiscard]] bool changes_signature() const noexcept
    {
        return table_->signatures.size() > 1;
    }

    // The tempo that a sample on this tick has. Before tick 0 it is the first one.
    [[nodiscard]] Tempo tempo_at(Tick tick) const noexcept EVENFLOW_REALTIME;
    // The highest there is anywhere.
    [[nodiscard]] Tempo fastest() const noexcept EVENFLOW_REALTIME { return table_->fastest; }
    // The next tick after this one where a change, or a step of a ramp, begins.
    [[nodiscard]] std::optional<Tick> next_step(Tick after) const noexcept EVENFLOW_REALTIME;
    // How long the song has run at a place in it, in seconds, and back.
    [[nodiscard]] double seconds_at(double tick) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double tick_at(double seconds) const noexcept EVENFLOW_REALTIME;

    // The song with `length` more ticks at `at`, at the tempo and in the bars of before, and
    // without those from `from` to `to` (TED-16). What comes after has the tempo it had.
    [[nodiscard]] TempoMap with_time_inserted(Tick at, Tick length) const;
    [[nodiscard]] TempoMap with_time_removed(Tick from, Tick to) const;

    // The bars there, counted from the last change of the time signature.
    [[nodiscard]] const Meter& meter_at(Tick tick) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::optional<Tick> next_signature(Tick after) const noexcept EVENFLOW_REALTIME;

    friend bool operator==(const TempoMap& a, const TempoMap& b) noexcept
    {
        return a.table_ == b.table_
               || (a.tempos() == b.tempos() && a.signatures() == b.signatures());
    }

private:
    // From one change to the next.
    struct Part {
        Tick from = 0;
        Tick to = 0; // of a ramp
        std::int32_t first = 0; // in hundredths of a BPM
        std::int32_t last = 0;  // the same without a ramp
        double seconds = 0.0;   // at `from`
        std::vector<double> sums{}; // in a ramp, at every `summed` steps from its start

        [[nodiscard]] bool ramps() const noexcept { return !sums.empty(); }
        [[nodiscard]] std::int32_t hundredths_at(Tick step_number) const noexcept
            EVENFLOW_REALTIME;
    };
    struct Table {
        std::vector<TempoChange> tempos;
        std::vector<SignatureChange> signatures;
        std::vector<Part> parts;
        std::vector<Meter> meters;
        Tempo fastest{};
    };
    static constexpr std::size_t summed = 64;

    [[nodiscard]] std::size_t part_at(Tick tick) const noexcept EVENFLOW_REALTIME;

    std::shared_ptr<const Table> table_;
};

// Samples to ticks and back along the song, from anywhere to anywhere: as TickRate does it for
// one tempo, and as that exactly where the song has only one. Across changes the samples are
// counted as the transport plays them; past `most_steps` of them they come from the table and
// can be one off.
class SongRate {
public:
    // Without a map, always at this rate: while a clock is followed, say. What it is given
    // must outlive it.
    constexpr SongRate(TickRate rate, const TempoMap* map = nullptr) noexcept // NOLINT
        : rate_(rate), map_(map)
    {
    }
    SongRate(std::uint32_t sample_rate, const TempoMap& map) noexcept
        : rate_(sample_rate, map.tempo_at(0)), map_(map.changes_tempo() ? &map : nullptr)
    {
    }

    [[nodiscard]] bool changes() const noexcept { return map_ != nullptr; }
    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return rate_.sample_rate(); }
    [[nodiscard]] TickRate at(Tick tick) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] TickPosition advance(TickPosition from, std::int64_t samples) const noexcept
        EVENFLOW_REALTIME;
    // Where it is `enough` or more, some number that is that too, found sooner: along a ramp
    // each step has to be looked at.
    [[nodiscard]] std::int64_t
    samples_until(TickPosition from, Tick t,
                  std::int64_t enough = std::numeric_limits<std::int64_t>::max()) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] std::int64_t samples_since(Tick t, TickPosition at) const noexcept
        EVENFLOW_REALTIME;
    // The ticks from the sample on which t sounded to `at`.
    [[nodiscard]] double ticks_since(Tick t, TickPosition at) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] const TempoMap* song() const noexcept { return map_; }

private:
    static constexpr int most_steps = 64;

    TickRate rate_;
    const TempoMap* map_;
};

} // namespace evenflow::engine
