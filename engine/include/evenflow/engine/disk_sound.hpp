// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A long sound that is played from the disk (DSK-1 to DSK-7).

#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/sound_source.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace evenflow::engine {

// Addresses for so many bytes, which have no memory until it is asked for (ADR 0023).
class AddressRange {
public:
    AddressRange() = default;
    // Throws std::bad_alloc.
    explicit AddressRange(std::size_t bytes);
    ~AddressRange();
    AddressRange(const AddressRange&) = delete;
    AddressRange& operator=(const AddressRange&) = delete;
    AddressRange(AddressRange&& other) noexcept;
    AddressRange& operator=(AddressRange&& other) noexcept;

    [[nodiscard]] std::byte* data() const noexcept { return data_; }
    // From and to a multiple of 64 KiB. fill() throws std::bad_alloc.
    void fill(std::size_t from, std::size_t bytes) const;
    void empty(std::size_t from, std::size_t bytes) const noexcept;

private:
    std::byte* data_ = nullptr;
    std::size_t bytes_ = 0;
};

class DiskReader;

// Its samples have addresses from the start, as if it were in memory whole, but only some of
// its parts are there. Whoever reads samples holds their parts meanwhile, and gets them only
// if they are there; the audio thread asks for what it will need, and a DiskReader brings it.
class DiskSound {
public:
    static constexpr std::size_t part_frames = 16'384; // 64 KiB of each channel

    // Throws std::bad_alloc if there are no addresses for it.
    explicit DiskSound(std::shared_ptr<const SoundSource> source);

    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return source_->sample_rate(); }
    [[nodiscard]] std::size_t channel_count() const noexcept { return channels_; }
    [[nodiscard]] std::size_t frames() const noexcept { return frames_; }
    [[nodiscard]] const std::shared_ptr<const SoundSource>& source() const noexcept
    {
        return source_;
    }
    // Only what is held may be read.
    [[nodiscard]] std::span<const float> channel(std::size_t index) const noexcept EVENFLOW_REALTIME
    {
        return {samples_[index], frames_};
    }

    // Any thread, without waiting; frames [first, end), which are cut to those there are.

    // Holds them if they are all there: they stay until release() of the same. False, and
    // nothing is held, if they are not.
    [[nodiscard]] bool hold(std::size_t first, std::size_t end) const noexcept EVENFLOW_REALTIME;
    void release(std::size_t first, std::size_t end) const noexcept EVENFLOW_REALTIME;
    // Asks for them: what is needed `now` comes before what is not yet. They stay for some
    // seconds after they were last asked for.
    void want(std::size_t first, std::size_t end, bool now) const noexcept EVENFLOW_REALTIME;

    // Threads that may wait.

    // Reads what of them is not there yet, and holds them. Throws AudioFileError, and
    // std::bad_alloc; then nothing is held.
    void hold_now(std::size_t first, std::size_t end) const;
    // Whether it could not be read: then no more of it comes.
    [[nodiscard]] bool failed() const noexcept { return failed_.load(std::memory_order_acquire); }
    [[nodiscard]] std::string failure() const;
    // The memory its parts take now.
    [[nodiscard]] std::size_t bytes() const noexcept;

private:
    friend class DiskReader;
    using Clock = std::chrono::steady_clock;

    struct Asked {
        std::atomic<std::uint64_t> now{0};
        std::atomic<std::uint64_t> ahead{0};
    };
    struct Loaded {
        std::size_t part = 0;
        Clock::time_point wanted{};
    };

    // Of a part: how many hold it, and this if it is there.
    static constexpr std::uint32_t there = 1U << 31U;

    [[nodiscard]] std::size_t parts_to(std::size_t frame) const noexcept EVENFLOW_REALTIME
    {
        return (std::min(frame, frames_) + part_frames - 1) / part_frames;
    }
    // Takes note of what is asked for, and brings one part of it, of that needed now or of any.
    // True if it did. Leaves the sound alone while another thread is at it.
    bool bring_one(bool needed_now, Clock::time_point now) const;
    // Lets go of what nobody has asked for since `before`.
    void let_go(Clock::time_point before) const;

    void note_asked(Clock::time_point now) const;                 // under mutex_
    void bring(std::size_t part, Clock::time_point now) const;    // under mutex_

    std::shared_ptr<const SoundSource> source_;
    std::size_t channels_;
    std::size_t frames_;
    std::array<AddressRange, 2> memory_;
    std::array<float*, 2> samples_{};
    std::size_t parts_;
    std::unique_ptr<std::atomic<std::uint32_t>[]> states_;
    std::unique_ptr<Asked[]> asked_; // a bit for each part
    mutable std::atomic<bool> failed_{false};
    mutable std::atomic<std::size_t> loaded_count_{0};

    mutable std::mutex mutex_; // of what follows, and of bringing and letting go
    mutable std::vector<Loaded> loaded_;
    mutable std::vector<std::size_t> now_;   // asked for, and not there yet
    mutable std::vector<std::size_t> ahead_;
    mutable std::string failure_;
};

// The threads that bring what is asked of the sounds. There are none until there is a sound.
class DiskReader {
public:
    DiskReader();
    ~DiskReader();
    DiskReader(const DiskReader&) = delete;
    DiskReader& operator=(const DiskReader&) = delete;
    DiskReader(DiskReader&&) = delete;
    DiskReader& operator=(DiskReader&&) = delete;

    // Brings what is asked of it, for as long as it lives.
    void add(const std::shared_ptr<const DiskSound>& sound);
    // Brings all that has been asked for up to now, before it returns: for an export (DSK-8).
    void bring_all();

    // How long a part stays after it was last asked for.
    static constexpr std::chrono::seconds stays{8};

private:
    // Several, so that a drive that stands still holds up the sounds on it and no others.
    static constexpr std::size_t thread_count = 4;

    void run();
    [[nodiscard]] std::vector<std::shared_ptr<const DiskSound>> sounds();

    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::weak_ptr<const DiskSound>> sounds_;
    std::size_t next_ = 0; // each thread begins at another
    bool ends_ = false;
    std::vector<std::thread> threads_;
};

} // namespace evenflow::engine
