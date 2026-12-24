// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Records sound from the audio thread into WAV files, without the audio thread ever waiting
// for the disk (REC-29). What comes in is put into chunks of memory, which a thread of the
// recorder's writes to the files. There is room for some seconds from the start; if the disk
// does not keep up, another thread adds more, up to a limit (REC-30).

#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/recorder_disk.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/waveform_overview.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>

namespace evenflow::engine {

struct RecordedChunk;

// One file that is being recorded: 32-bit floats, mono or stereo (REC-26). It can be read
// at any moment, and has what had been written then; above 4 GB it goes on as RF64.
class RecordedSound {
public:
    RecordedSound(std::filesystem::path file, std::uint32_t channels);
    ~RecordedSound();
    RecordedSound(const RecordedSound&) = delete;
    RecordedSound& operator=(const RecordedSound&) = delete;
    RecordedSound(RecordedSound&&) = delete;
    RecordedSound& operator=(RecordedSound&&) = delete;

    [[nodiscard]] const std::filesystem::path& file() const noexcept { return file_; }
    [[nodiscard]] std::uint32_t channels() const noexcept { return channels_; }
    // How many frames were recorded, and how many of them the file has. Any thread.
    [[nodiscard]] std::uint64_t frames() const noexcept
    {
        return frames_.load(std::memory_order_acquire);
    }
    [[nodiscard]] std::uint64_t written() const noexcept
    {
        return written_.load(std::memory_order_acquire);
    }
    // How many of those whoever reads the file finds: it says so itself, now and then.
    [[nodiscard]] std::uint64_t readable() const noexcept
    {
        return readable_.load(std::memory_order_acquire);
    }
    // Whether nothing more is recorded into it, and whether that is since there was no more
    // memory.
    [[nodiscard]] bool ended() const noexcept { return ended_.load(std::memory_order_acquire); }
    [[nodiscard]] bool cut_short() const noexcept
    {
        return cut_short_.load(std::memory_order_acquire);
    }
    // Whether all of it is on the disk, and the file is whole.
    [[nodiscard]] bool finished() const noexcept
    {
        return finished_.load(std::memory_order_acquire);
    }

    // The lowest and highest sample, over its channels, of the next
    // WaveformOverview::frames_per_peak frames that were recorded, whatever the disk does. One
    // thread, which looks more often than every few seconds, or some are silent.
    [[nodiscard]] std::optional<Peak> take_peak() noexcept { return peaks_.try_pop(); }

private:
    friend class SoundRecorder;

    void add_to_peak(const float* left, const float* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME;

    std::filesystem::path file_;
    std::uint32_t channels_;
    std::atomic<std::uint64_t> frames_{0};
    std::atomic<std::uint64_t> written_{0};
    std::atomic<std::uint64_t> readable_{0};
    std::atomic<bool> ended_{false};
    std::atomic<bool> cut_short_{false};
    std::atomic<bool> finished_{false};
    // The audio thread's: what is being filled. There is one until it has ended.
    RecordedChunk* filling_ = nullptr;
    Peak peak_{};
    std::size_t peak_frames_ = 0;
    std::uint32_t silent_peaks_ = 0; // that there was no room for
    SpscQueue<Peak, 8192> peaks_;
    // The writer's.
    std::unique_ptr<RecorderFile> open_;
    bool head_is_old_ = false;
};

struct RecorderLimits {
    double seconds = 10.0;                       // of every sound that there is always room for
    std::size_t memory = std::size_t{1} << 30;   // in bytes, for all of them
    std::uint64_t spared = 100'000'000;          // bytes of the disk that are left free
    std::uint64_t riff = 0xFFFF'FFFF;            // above this a file is RF64
    std::chrono::milliseconds round{50};         // how often the threads look
    std::chrono::milliseconds again{250};        // how long after the disk failed
    std::chrono::milliseconds flush{1500};       // how often it all reaches the disk itself
    std::chrono::milliseconds last_wait{3000};   // for a disk that fails, at the end
};

class SoundRecorder {
public:
    enum class DiskState : std::uint8_t {
        keeps_up,
        behind,  // it is slow, or stands still
        full,    // but for what is spared
        failing, // it does not take what is written, or lets no file be made
    };

    // `disk` must outlive it.
    SoundRecorder(RecorderDisk& disk, std::uint32_t sample_rate, const RecorderLimits& limits = {});
    // Writes what is left, for as long as the disk takes it.
    ~SoundRecorder();
    SoundRecorder(const SoundRecorder&) = delete;
    SoundRecorder& operator=(const SoundRecorder&) = delete;
    SoundRecorder(SoundRecorder&&) = delete;
    SoundRecorder& operator=(SoundRecorder&&) = delete;

    // ---- UI thread --------------------------------------------------------------
    // A new sound of one or two channels. The file is made by the recorder's own thread, and
    // must not be there yet. The recorder keeps it alive until it is finished(), and the caller
    // for as long as the audio thread may use it. Null if there is no memory for it. Whatever
    // is begun must be ended.
    [[nodiscard]] std::shared_ptr<RecordedSound> begin(std::filesystem::path file,
                                                       std::uint32_t channels);
    [[nodiscard]] DiskState disk_state() const noexcept;
    // How long the disk has room for sounds of so many channels in all, there beside what is
    // spared (REC-31).
    [[nodiscard]] double seconds_left(const std::filesystem::path& folder,
                                      std::size_t channels) const;
    // The same before there is a recorder.
    [[nodiscard]] static double seconds_left(RecorderDisk& disk,
                                             const std::filesystem::path& folder,
                                             std::size_t channels, std::uint32_t sample_rate,
                                             const RecorderLimits& limits = {});

    // ---- Audio thread, or another while that does not run ------------------------
    // Records so many frames more. Null is silence, and so is what is not a number (SIG-5).
    // Does nothing for a sound that has ended. If there is no more memory, this ends the sound,
    // and every other at its next call.
    void write(RecordedSound& sound, const float* left, const float* right,
               std::size_t frames) noexcept EVENFLOW_REALTIME;
    // Nothing more comes.
    void end(RecordedSound& sound) noexcept EVENFLOW_REALTIME;

private:
    struct Parts;

    void write_out();
    void keep_room();
    [[nodiscard]] bool put(RecordedChunk& chunk);
    [[nodiscard]] bool put_head(RecordedSound& sound);
    void refresh_files();
    // Whether there is more to come. If not, the sound may be gone.
    bool pass_on(RecordedSound& sound, bool last) noexcept EVENFLOW_REALTIME;

    RecorderDisk& disk_;
    std::uint32_t sample_rate_;
    RecorderLimits limits_;
    std::unique_ptr<Parts> parts_;
};

} // namespace evenflow::engine
