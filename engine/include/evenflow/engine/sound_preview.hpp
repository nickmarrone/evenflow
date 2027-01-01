// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/transport.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>

namespace evenflow::engine {

// Plays one sound at a time beside the Project (BRW-8): what is chosen in the browser. The
// engine puts it on the cue output, or on Main behind what records and exports take of it.
//
// The sound is made ready before (sound_for_preview()), so the audio thread only reads it. The
// UI thread hands it over, and lets go of it once it has come back.
class SoundPreview {
public:
    static constexpr double default_volume = 0.5;

    SoundPreview() = default;
    // While no block is processed.
    ~SoundPreview();
    SoundPreview(const SoundPreview&) = delete;
    SoundPreview& operator=(const SoundPreview&) = delete;
    SoundPreview(SoundPreview&&) = delete;
    SoundPreview& operator=(SoundPreview&&) = delete;

    // ---- UI thread ------------------------------------------------------------

    // In place of what it plays, at the next block; with `on_beat` on the next beat while the
    // transport plays. `sound` is at the engine's sample rate and in memory.
    void play(std::shared_ptr<const AudioData> sound, bool on_beat);
    void stop();
    // Linear, from 0 to 1; clamped. NaN is ignored.
    void set_volume(double volume) noexcept;
    [[nodiscard]] double volume() const noexcept { return volume_.load(std::memory_order_relaxed); }
    // Whether one sounds, or waits for its beat.
    [[nodiscard]] bool busy() const noexcept { return busy_.load(std::memory_order_relaxed); }

    // ---- Audio thread ---------------------------------------------------------

    // Writes frames [begin, begin + count) of the block. What starts on a beat starts `late`
    // frames after it, as Main's sound does. One that ends early fades over `fade_frames`.
    void render(const TransportBlock& block, std::size_t begin, std::size_t count,
                std::size_t late, std::size_t fade_frames, double* left,
                double* right) noexcept EVENFLOW_REALTIME;
    // Ends it at once.
    void silence() noexcept EVENFLOW_REALTIME;

private:
    struct Job {
        std::shared_ptr<const AudioData> sound; // null: silence
        bool on_beat = false;
    };
    // One that sounds.
    struct Voice {
        Job* job = nullptr;
        bool waits = false;     // for a beat
        std::size_t wait = 0;   // frames until it starts, once the beat is known
        std::size_t at = 0;     // in the sound
        std::size_t fading = 0; // frames that are left of its fade; 0: it does not fade
        std::size_t fade = 0;   // all of them
    };

    void hand_over(std::unique_ptr<Job> job);
    void collect();
    void end(Voice& voice) noexcept EVENFLOW_REALTIME;
    void add(Voice& voice, std::size_t count, double* left, double* right) noexcept
        EVENFLOW_REALTIME;

    std::atomic<Job*> next_{nullptr};
    SpscQueue<Job*, 64> done_; // each hand-over collects them, so it never fills
    std::atomic<double> volume_{default_volume};
    std::atomic<bool> busy_{false};

    // Audio thread only.
    Voice now_;
    Voice before_; // it fades
};

// What a preview is to go with.
struct PreviewTime {
    Tempo tempo;
    TimeSignature signature;
};
// The sound of a file as it is previewed, at `sample_rate` and no longer than `longest` seconds.
// With `in_time` it is stretched to that tempo, if the file has one that is sure, and sounds as
// a clip of it would. Throws AudioFileError. Takes its time: not on the UI thread.
[[nodiscard]] std::shared_ptr<const AudioData>
sound_for_preview(const std::filesystem::path& file, std::uint32_t sample_rate, double longest,
                  const std::optional<PreviewTime>& in_time);

} // namespace evenflow::engine
