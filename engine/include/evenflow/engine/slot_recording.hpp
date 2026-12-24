// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A recording into an empty Slot (GRID-72): from a launch boundary to another, or for so many
// bars, and on the sample on which it ends its clip plays from its start (GRID-74).
//
// Until the clip is in the Project, the render graph has a clip of the same id that plays this:
// what came in, out of memory, by Anchors that the audio thread sets where the tempo changes;
// or the notes that the UI thread has made of what was played.

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/stretch.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

class AudioData;
struct StretchPlan;

class SlotRecording {
public:
    enum class State : std::uint8_t {
        waits,   // for its boundary
        records,
        ended,   // its clip is whole, but for what is still on its way in
        dropped, // it never began: the launch was cancelled, or another came in its place
    };
    // As it is asked for.
    struct Wanted {
        TrackId track{};
        ClipId clip{};           // the id its clip gets: Project::reserve_clip_id()
        std::uint32_t group = 0; // those of one press, which begin and end together (GRID-75)
        Tick length = 0;         // or 0, until it is ended (GRID-73)
        std::uint32_t channels = 0; // of an Audio Track; 0 for notes
    };
    // The sound is kept in memory for so long, in seconds: the clip plays it from there until
    // its file has been read.
    static constexpr std::size_t seconds_in_memory = 60;

    // `late`: how many frames after what it was played to is rendered a sound comes in.
    // `block`: the most frames of a block of the device.
    SlotRecording(const Wanted& wanted, std::uint32_t sample_rate, std::uint64_t late,
                  std::size_t block);
    ~SlotRecording();
    SlotRecording(const SlotRecording&) = delete;
    SlotRecording& operator=(const SlotRecording&) = delete;
    SlotRecording(SlotRecording&&) = delete;
    SlotRecording& operator=(SlotRecording&&) = delete;

    [[nodiscard]] const Wanted& wanted() const noexcept { return wanted_; }
    [[nodiscard]] bool has_sound() const noexcept { return wanted_.channels > 0; }
    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return sample_rate_; }
    [[nodiscard]] std::uint64_t late() const noexcept { return late_; }

    // Of one of notes, those that were played up to now. UI thread.
    std::vector<MidiNote> notes{};
    std::vector<ControllerCurve> controllers{};
    // The Project has its clip: from then on that is played, or nothing. UI thread.
    bool in_project = false;

    // ---- Any thread ----------------------------------------------------------------
    [[nodiscard]] State state() const noexcept { return state_.load(std::memory_order_acquire); }
    // Its track stops at the end, in place of playing the clip.
    void set_then_stops(bool stops) noexcept
    {
        then_stops_.store(stops, std::memory_order_relaxed);
    }
    [[nodiscard]] bool then_stops() const noexcept
    {
        return then_stops_.load(std::memory_order_relaxed);
    }
    // How long it is up to now, and once it has ended.
    [[nodiscard]] Tick length() const noexcept { return length_.load(std::memory_order_acquire); }
    // The device's frame on which it began, and on which it ended.
    [[nodiscard]] std::uint64_t from_frame() const noexcept
    {
        return from_frame_.load(std::memory_order_acquire);
    }
    [[nodiscard]] std::uint64_t until_frame() const noexcept
    {
        return until_frame_.load(std::memory_order_acquire);
    }
    [[nodiscard]] Tempo tempo() const noexcept
    {
        return Tempo::from_bpm(bpm_.load(std::memory_order_relaxed));
    }
    // Where the tempo changed: ticks from the start, and the frames of its file, whose first
    // is that on which it began. The first is its start; once it has ended the last is its end.
    [[nodiscard]] std::span<const Anchor> anchors() const noexcept EVENFLOW_REALTIME
    {
        return {anchors_.get(), anchor_count_.load(std::memory_order_acquire)};
    }

    // Where the device lost some of what came in, as frames of its file (REC-32).
    [[nodiscard]] std::span<const RecordingGap> gaps() const noexcept
    {
        return {gaps_.get(), gap_count_.load(std::memory_order_acquire)};
    }
    // It is to end where it is, at once, or not to begin.
    void stop() noexcept { stop_.store(true, std::memory_order_release); }
    [[nodiscard]] bool stops() const noexcept { return stop_.load(std::memory_order_acquire); }

    // ---- The audio thread's ---------------------------------------------------------
    [[nodiscard]] bool begun() const noexcept EVENFLOW_REALTIME
    {
        return state() == State::records || state() == State::ended;
    }
    // Whether it has been launched, which happens once.
    bool asked = false;
    int stood = 0; // the blocks for which it was not, since the transport stood
    void drop() noexcept EVENFLOW_REALTIME;
    // On the device's frame `frame`, at `ticks_per_frame`.
    void begin(std::uint64_t frame, double ticks_per_frame) noexcept EVENFLOW_REALTIME;
    // The song goes on at `ticks_per_frame` from there, so long after its start.
    void go_on(Tick length, std::uint64_t frame, double ticks_per_frame) noexcept
        EVENFLOW_REALTIME;
    // It has come so far.
    void come_to(Tick length, std::uint64_t frame) noexcept EVENFLOW_REALTIME;
    void end(Tick length, std::uint64_t frame) noexcept EVENFLOW_REALTIME;
    // How many passes the clip must wait for what it plays first to have come in, once it has
    // ended (GRID-74).
    [[nodiscard]] int passes_late() const noexcept EVENFLOW_REALTIME;
    // How the clip plays, for one with a sound, and what.
    [[nodiscard]] const StretchPlan& plan() const noexcept { return *plan_; }
    [[nodiscard]] const std::shared_ptr<AudioData>& head() const noexcept { return head_; }
    // The next `frames` frames of the file came in.
    void take(const float* left, const float* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME;
    // Before them the device lost about so many, or 0 if that is not known.
    void lose(std::uint32_t frames) noexcept EVENFLOW_REALTIME;
    // Where the loop of one of notes ends: far away until it has ended.
    [[nodiscard]] const Tick& loop_end() const noexcept { return loop_end_; }

private:
    static constexpr std::size_t most_anchors = 1U << 14U;
    // In a ramp of the tempo there is an Anchor each time it has gone on for so long.
    static constexpr Tick anchor_step = ticks_per_quarter_note / 4;

    void add_anchor(Tick tick, std::uint64_t frame) noexcept EVENFLOW_REALTIME;

    Wanted wanted_;
    std::uint32_t sample_rate_;
    std::uint64_t late_;
    std::size_t block_;
    std::atomic<State> state_{State::waits};
    std::atomic<bool> then_stops_{false};
    std::atomic<Tick> length_{0};
    std::atomic<std::uint64_t> from_frame_{0};
    std::atomic<std::uint64_t> until_frame_{0};
    std::atomic<double> bpm_{120.0};
    std::unique_ptr<Anchor[]> anchors_; // never more than most_anchors
    std::atomic<std::size_t> anchor_count_{0};

    double speed_ = 0.0;
    bool steady_ = true;
    bool owes_anchor_ = false; // for a change of speed that came too soon after the last
    std::unique_ptr<StretchPlan> plan_;
    std::shared_ptr<AudioData> head_;
    std::uint64_t taken_ = 0; // frames of the file
    static constexpr std::size_t most_gaps = 256;
    std::unique_ptr<RecordingGap[]> gaps_ = std::make_unique<RecordingGap[]>(most_gaps);
    std::atomic<std::size_t> gap_count_{0};
    std::atomic<bool> stop_{false};
    Tick loop_end_;
};

} // namespace evenflow::engine
