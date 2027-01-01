// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What armed Audio Tracks take in while it is recorded (REC-10): each take is one sound on its
// way from the device, or from other tracks, to a SoundRecorder.

#include "device_input.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/slot_recording.hpp>
#include <evenflow/engine/sound_memory.hpp>
#include <evenflow/engine/sound_recorder.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/voltage_tape.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

class RenderGraph;

struct SoundTake {
    // As the UI thread makes it.
    std::uint32_t number = 0;
    TrackId track{};
    std::shared_ptr<SoundRecorder> recorder;
    std::shared_ptr<RecordedSound> sound;
    std::optional<InputChannels> input; // of the device
    bool takes_tracks = false;          // what other tracks bring, as well or alone
    bool takes_main = false;            // the same of Main (TRK-33)
    // Or a voltage (REC-42): the graph puts it into `brought`, full scale for
    // CvLevelDevice::sound_volts.
    std::shared_ptr<VoltageTape> voltage{};
    // How many frames after a place of the song was rendered what was played to it comes in:
    // the file goes on for as long after the end (REC-17).
    std::uint64_t late = 0;
    // Or it is recorded into a Slot, which says from which frame of the device to which.
    std::shared_ptr<SlotRecording> slot{};
    // Or it is remembered, whether anything is recorded or not (REC-38), and has no recorder.
    std::shared_ptr<SoundMemory> memory{};
    // Whether it goes by what is recorded into the Timeline.
    [[nodiscard]] bool goes_by_song() const noexcept EVENFLOW_REALTIME
    {
        return slot == nullptr && memory == nullptr;
    }

    // From the UI thread, and back to it.
    std::atomic<bool> stop{false};
    std::atomic<bool> done{false};

    // ---- The audio thread's --------------------------------------------------------
    // `nears`: what comes in goes into the file already, before what is recorded (REC-20).
    enum class State : std::uint8_t { waits, nears, records, leaves };
    State state = State::waits;
    bool over = false;
    std::uint64_t begins_at = 0; // the device's frame on which the file begins
    std::uint64_t ends_at = 0; // while it leaves: the device's frame
    // What other tracks brought in this block, and in those before: it goes into the file as
    // much later as what comes from the device does, so that one place of the file is one
    // place of the song for both.
    std::array<std::vector<float>, 2> brought;
    std::array<std::vector<float>, 2> held; // a ring, or empty
    std::size_t held_at = 0;
    std::array<std::vector<float>, 2> whole; // the block that is written
    // Where the device lost some, what comes after begins where it broke off (REC-32).
    std::array<float, 2> last{};
    std::array<float, 2> step{};
    std::size_t step_left = 0;
};

class SoundTakes {
public:
    static constexpr std::size_t capacity = 256;

    SoundTakes() { active_.reserve(capacity); }

    // ---- UI thread -----------------------------------------------------------------
    // False if there are too many.
    bool add(std::unique_ptr<SoundTake> take);
    // It is recorded up to the next block, and leaves.
    void stop(std::uint32_t number) noexcept;
    // Frees those that are done.
    void reclaim();
    [[nodiscard]] bool has(TrackId track) const noexcept;
    // Whether one is recorded, or waits to be, that takes Main; a memory does not count.
    [[nodiscard]] bool has_main() const noexcept;
    // For so many frames in each block.
    void prepare(std::size_t block_frames);

    // ---- Audio thread, or another while no block runs --------------------------------
    // After what the graph has rendered of the block, from that frame on.
    void take_voltages(const RenderGraph& graph, std::size_t from, std::size_t frames) noexcept
        EVENFLOW_REALTIME;
    // First in a block of the device.
    void begin_block(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Before a part of the block, which begins `from` frames into it. No track's clips rest yet.
    void listen(RenderGraph& graph, std::size_t from) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::span<SoundTake* const> active() const noexcept EVENFLOW_REALTIME
    {
        return active_;
    }
    // The same as has_main().
    [[nodiscard]] bool records_main() const noexcept EVENFLOW_REALTIME;
    // Main as it goes out, but for the metronome, from that frame of the block on.
    void take_main(const double* left, const double* right, std::size_t at,
                   std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Last in the block, whose first frame is the device's `frame`. `gap`: the device lost
    // some before it, about `lost`.
    void write(std::span<const float* const> inputs, std::uint64_t frame, std::size_t frames,
               bool gap, std::uint32_t lost, std::size_t fade_frames) noexcept EVENFLOW_REALTIME;
    // After it: the graph may be on its way out by the next.
    void stop_listening(RenderGraph& graph) noexcept EVENFLOW_REALTIME;
    // Nothing more comes in, for any.
    void end_all() noexcept EVENFLOW_REALTIME;

private:
    void end(SoundTake& take) noexcept EVENFLOW_REALTIME;
    // What other tracks brought for the take, which two of one track share.
    [[nodiscard]] const std::array<std::vector<float>, 2>& brought_for(const SoundTake& take) const
        noexcept EVENFLOW_REALTIME;
    void drop_ended() noexcept EVENFLOW_REALTIME;

    std::vector<std::unique_ptr<SoundTake>> takes_;
    std::array<std::vector<float>, 2> main_; // of this block
    SpscQueue<SoundTake*, capacity> added_;
    std::vector<SoundTake*> active_; // the audio thread's; never more than its capacity
};

} // namespace evenflow::engine
