// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The notes of a MIDI Track as CV. What is per voice (VOX-1) is there once for each of the
// NoteVoices, a lane each, and what is not hears the lane of the note it follows (VOX-4).

#include <evenflow/engine/cv_cycle.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/note_voices.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace evenflow::engine {

// The note of one voice (VOX-2).
class CvVoiceNote final : public CvModule {
public:
    enum Output : std::size_t {
        gate,
        pitch,    // an octave is a volt, and note 60 is 0 V
        velocity, // from 0 V at velocity 1 to 10 V at 127
        random,   // drawn when the note starts, from -5 V to 5 V
        bend,     // how far it is bent, an octave a volt
        pressure, // from 0 V to 10 V, as are the two after it
        slide,
        release, // how fast its key came up: 0 V until then
        outputs
    };

    explicit CvVoiceNote(std::size_t voice) : voice_(voice) {}

    // Before a run() of the graph in which something happens to the voice: the events of the
    // block, which starts at `now` on the graph's clock. They are read during the run.
    void hear(std::span<const NoteVoices::Event> events,
              std::span<const NoteVoices::Moved> moved, std::int64_t now) noexcept
        EVENFLOW_REALTIME;
    // The note the voice already has, on the next run().
    void has(const NoteVoices::Voice& voice) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] CvPorts ports() const noexcept override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    void find_next() noexcept EVENFLOW_REALTIME;
    void set(double pitch, std::uint8_t velocity, double random) noexcept EVENFLOW_REALTIME;
    void express(NoteExpressionKind kind, double value) noexcept EVENFLOW_REALTIME;

    std::size_t voice_;
    std::span<const NoteVoices::Event> events_{};
    std::size_t next_ = 0;
    std::span<const NoteVoices::Moved> moved_{};
    std::size_t next_moved_ = 0;
    std::int64_t block_ = 0;
    bool on_ = false;
    double pitch_ = 0.0;
    double velocity_ = 0.0;
    double random_ = 0.0;
    std::array<double, note_expression_kinds> expression_{}; // in volts
    double release_ = 0.0;
};

// One value of what is per voice: that of the voice the notes follow. Its inputs are the lanes.
class CvFollowedVoice final : public CvModule {
public:
    // The first moves over to another voice in a few milliseconds (VOX-4), for controls. The
    // second does it at once, for a note's pitch where something plays by it.
    enum Output : std::size_t { smooth, at_once, outputs };

    // `range` is that of what it hears.
    explicit CvFollowedVoice(CvRange range) : ranges_{range, range} {}

    // Before each run() of the graph, as with CvVoiceNote; also when nothing happens.
    void hear(const NoteVoices& notes, std::int64_t now) noexcept EVENFLOW_REALTIME
    {
        hear(notes.events(), notes.followed_before(), now);
    }
    // The same with only some of the events, and the voice that is followed before them.
    void hear(std::span<const NoteVoices::Event> events, std::optional<std::size_t> before,
              std::int64_t now) noexcept EVENFLOW_REALTIME;

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        trail_.prepare(sample_rate);
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    // To the next event at which a note starts.
    void find_next() noexcept EVENFLOW_REALTIME;

    std::array<CvRange, outputs> ranges_;
    std::span<const NoteVoices::Event> events_{};
    std::size_t next_ = 0;
    std::int64_t block_ = 0;
    std::optional<std::size_t> before_{}; // where the block starts
    bool moved_ = false;                  // to that
    std::optional<std::size_t> followed_{};
    CvTrail trail_{};
};

} // namespace evenflow::engine
