// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/sound_recorder.hpp>

#include "wav_head.hpp"

#include <evenflow/engine/spsc_queue.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace evenflow::engine {

// The samples go to the file as they lie in memory.
static_assert(std::endian::native == std::endian::little);

// Some of a sound, its channels taking turns.
struct RecordedChunk {
    static constexpr std::size_t samples_in_all = 8160; // with the rest below 32 KiB

    RecordedSound* sound = nullptr;
    std::uint64_t at = 0; // the sound's frames before it
    std::uint32_t frames = 0;
    bool last = false;
    std::array<float, samples_in_all> samples{};
};

RecordedSound::RecordedSound(std::filesystem::path file, std::uint32_t channels)
    : file_(std::move(file)), channels_(channels)
{
}

RecordedSound::~RecordedSound() = default;

struct SoundRecorder::Parts {
    static constexpr std::size_t most_chunks = std::size_t{1} << 15;
    using Chunks = SpscQueue<RecordedChunk*, most_chunks>;

    // From whoever holds the mutex to the audio thread, and from there to the writer.
    Chunks empty;
    Chunks full;
    std::atomic<std::size_t> empty_count{0};
    // There was no chunk for the audio thread: every sound ends.
    std::atomic<bool> no_room{false};
    std::atomic<DiskState> disk{DiskState::keeps_up}; // as the last write went
    std::atomic<bool> behind{false};

    // The mutex guards the following. The audio thread never takes it.
    std::mutex mutex;
    std::condition_variable wake;
    std::vector<std::unique_ptr<RecordedChunk>> chunks;
    // While there is no sound, for which the audio thread would take some; with the mutex.
    void take_back()
    {
        while (empty.try_pop()) {
        }
        empty_count.store(0, std::memory_order_relaxed);
        chunks.clear();
    }
    std::vector<std::shared_ptr<RecordedSound>> sounds; // that are not finished
    bool stopping = false;

    // The writer's.
    std::deque<RecordedChunk*> waiting;
    std::vector<RecordedSound*> open;

    std::thread writer;
    std::thread keeper;
};

namespace {

std::size_t chunks_for(double seconds, std::uint32_t sample_rate, std::uint32_t channels)
{
    const double samples = std::ceil(seconds * sample_rate) * channels;
    return static_cast<std::size_t>(
               std::ceil(samples / static_cast<double>(RecordedChunk::samples_in_all)))
           + 1;
}

} // namespace

SoundRecorder::SoundRecorder(RecorderDisk& disk, std::uint32_t sample_rate,
                             const RecorderLimits& limits)
    : disk_(disk), sample_rate_(sample_rate), limits_(limits), parts_(std::make_unique<Parts>())
{
    if (sample_rate == 0) {
        throw std::invalid_argument("SoundRecorder: there is no such rate");
    }
    parts_->writer = std::thread([this] { write_out(); });
    parts_->keeper = std::thread([this] { keep_room(); });
}

SoundRecorder::~SoundRecorder()
{
    {
        const std::scoped_lock lock(parts_->mutex);
        parts_->stopping = true;
    }
    parts_->wake.notify_all();
    parts_->keeper.join();
    parts_->writer.join();
}

// ---- UI thread ------------------------------------------------------------------

std::shared_ptr<RecordedSound> SoundRecorder::begin(std::filesystem::path file,
                                                    std::uint32_t channels)
{
    if (channels != 1 && channels != 2) {
        throw std::invalid_argument("SoundRecorder: a sound has one or two channels");
    }
    auto sound = std::make_shared<RecordedSound>(std::move(file), channels);
    const std::scoped_lock lock(parts_->mutex);
    if (parts_->sounds.empty()) {
        parts_->take_back();
        parts_->no_room.store(false, std::memory_order_release);
    }
    const std::size_t most =
        std::min(limits_.memory / sizeof(RecordedChunk), Parts::most_chunks);
    std::size_t wanted = 1 + chunks_for(limits_.seconds, sample_rate_, channels);
    for (const auto& other : parts_->sounds) {
        wanted += 1 + chunks_for(limits_.seconds, sample_rate_, other->channels_);
    }
    if (parts_->chunks.size() >= most) {
        return nullptr;
    }
    try {
        parts_->sounds.push_back(sound);
        parts_->chunks.push_back(std::make_unique<RecordedChunk>());
        sound->filling_ = parts_->chunks.back().get();
        sound->filling_->sound = sound.get();
        while (parts_->chunks.size() < std::min(wanted, most)) {
            parts_->chunks.push_back(std::make_unique<RecordedChunk>());
            parts_->empty_count.fetch_add(1, std::memory_order_relaxed);
            parts_->empty.try_push(parts_->chunks.back().get());
        }
    } catch (const std::bad_alloc&) {
        if (sound->filling_ == nullptr) {
            std::erase(parts_->sounds, sound);
            return nullptr;
        }
        // There is some room, and the keeper looks for more.
    }
    return sound;
}

SoundRecorder::DiskState SoundRecorder::disk_state() const noexcept
{
    const DiskState disk = parts_->disk.load(std::memory_order_acquire);
    return disk == DiskState::keeps_up && parts_->behind.load(std::memory_order_acquire)
               ? DiskState::behind
               : disk;
}

double SoundRecorder::seconds_left(const std::filesystem::path& folder, std::size_t channels) const
{
    return seconds_left(disk_, folder, channels, sample_rate_, limits_);
}

double SoundRecorder::seconds_left(RecorderDisk& disk, const std::filesystem::path& folder,
                                   std::size_t channels, std::uint32_t sample_rate,
                                   const RecorderLimits& limits)
{
    const std::uint64_t room = disk.room(folder);
    const double usable = room > limits.spared ? static_cast<double>(room - limits.spared) : 0.0;
    return usable
           / (static_cast<double>(std::max<std::size_t>(channels, 1) * sizeof(float))
              * sample_rate);
}

// ---- Audio thread ---------------------------------------------------------------

void RecordedSound::add_to_peak(const float* left, const float* right,
                                std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const auto sample = [](const float* side, std::size_t n) {
        return side != nullptr && std::isfinite(side[n]) ? side[n] : 0.0F;
    };
    for (std::size_t n = 0; n < frames; ++n) {
        const float one = sample(left, n);
        const float other = channels_ > 1 ? sample(right, n) : one;
        if (peak_frames_ == 0) {
            peak_ = {.min = std::min(one, other), .max = std::max(one, other)};
        } else {
            peak_.min = std::min({peak_.min, one, other});
            peak_.max = std::max({peak_.max, one, other});
        }
        if (++peak_frames_ == WaveformOverview::frames_per_peak) {
            peak_frames_ = 0;
            while (silent_peaks_ > 0 && peaks_.try_push(Peak{})) {
                --silent_peaks_; // the rest stay where they belong
            }
            if (silent_peaks_ > 0 || !peaks_.try_push(peak_)) {
                ++silent_peaks_;
            }
        }
    }
}

void SoundRecorder::write(RecordedSound& sound, const float* left, const float* right,
                          std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (sound.filling_ == nullptr) {
        return;
    }
    if (parts_->no_room.load(std::memory_order_relaxed)) {
        sound.cut_short_.store(true, std::memory_order_release);
        end(sound);
        return;
    }
    sound.add_to_peak(left, right, frames);
    const std::size_t channels = sound.channels_;
    const std::array<const float*, 2> sides{left, right};
    const std::size_t most = RecordedChunk::samples_in_all / channels;
    for (std::size_t from = 0; from < frames;) {
        RecordedChunk& chunk = *sound.filling_;
        const std::size_t count = std::min(frames - from, most - chunk.frames);
        for (std::size_t side = 0; side < channels; ++side) {
            float* to = &chunk.samples[chunk.frames * channels + side];
            for (std::size_t n = 0; n < count; ++n) {
                const float sample = sides[side] != nullptr ? sides[side][from + n] : 0.0F;
                to[n * channels] = std::isfinite(sample) ? sample : 0.0F;
            }
        }
        chunk.frames += static_cast<std::uint32_t>(count);
        from += count;
        sound.frames_.fetch_add(count, std::memory_order_release);
        if (chunk.frames == most) {
            if (!pass_on(sound, false)) {
                return;
            }
        }
    }
}

void SoundRecorder::end(RecordedSound& sound) noexcept EVENFLOW_REALTIME
{
    if (sound.filling_ != nullptr) {
        static_cast<void>(pass_on(sound, true));
    }
}

// The next chunk is taken before this one goes, so that this one can say that it is the last.
bool SoundRecorder::pass_on(RecordedSound& sound, bool last) noexcept EVENFLOW_REALTIME
{
    RecordedChunk* const chunk = sound.filling_;
    RecordedChunk* next = nullptr;
    if (!last) {
        if (const auto taken = parts_->empty.try_pop()) {
            next = *taken;
            parts_->empty_count.fetch_sub(1, std::memory_order_relaxed);
            next->sound = &sound;
            next->at = chunk->at + chunk->frames;
            next->frames = 0;
            next->last = false;
        } else {
            parts_->no_room.store(true, std::memory_order_relaxed);
            sound.cut_short_.store(true, std::memory_order_release);
        }
    }
    chunk->last = next == nullptr;
    sound.filling_ = next;
    if (next == nullptr) {
        sound.ended_.store(true, std::memory_order_release);
    }
    // There is a place for every chunk. After the last the sound may be gone.
    parts_->full.try_push(chunk);
    return next != nullptr;
}

// ---- The writer -------------------------------------------------------------------

void SoundRecorder::write_out()
{
    using Clock = std::chrono::steady_clock;
    Parts& parts = *parts_;
    Clock::time_point refreshed = Clock::now();
    std::optional<Clock::time_point> gives_up;
    bool took_all = true;
    for (;;) {
        bool stopping = false;
        {
            std::unique_lock lock(parts.mutex);
            parts.wake.wait_for(lock, took_all ? limits_.round : limits_.again,
                                [&] { return parts.stopping && !gives_up; });
            stopping = parts.stopping;
        }
        if (stopping && !gives_up) {
            gives_up = Clock::now() + limits_.last_wait;
        }
        while (const auto chunk = parts.full.try_pop()) {
            parts.waiting.push_back(*chunk);
        }
        took_all = true;
        while (!parts.waiting.empty()) {
            RecordedChunk* const chunk = parts.waiting.front();
            if (!put(*chunk)) {
                took_all = false;
                break;
            }
            parts.waiting.pop_front();
            const std::scoped_lock lock(parts.mutex);
            if (chunk->last) {
                // Whoever sees that can begin another at once, in the room that this leaves.
                chunk->sound->finished_.store(true, std::memory_order_release);
                std::erase(parts.open, chunk->sound);
                std::erase_if(parts.sounds,
                              [&](const auto& each) { return each.get() == chunk->sound; });
            }
            parts.empty_count.fetch_add(1, std::memory_order_relaxed);
            parts.empty.try_push(chunk);
        }
        if (took_all) {
            parts.disk.store(DiskState::keeps_up, std::memory_order_release);
        }
        if (Clock::now() - refreshed >= limits_.flush) {
            refresh_files();
            refreshed = Clock::now();
        }
        if (stopping && (took_all || Clock::now() >= *gives_up)) {
            refresh_files();
            return;
        }
    }
}

// Can be done again if it did not go well: everything has its place in the file.
bool SoundRecorder::put(RecordedChunk& chunk)
{
    RecordedSound& sound = *chunk.sound;
    if (chunk.last && chunk.at + chunk.frames == 0) {
        return true; // there is no file of nothing
    }
    const auto fails = [this](DiskState how) {
        parts_->disk.store(how, std::memory_order_release);
        return false;
    };
    const std::uint64_t frame_bytes = sizeof(float) * sound.channels_;
    const std::uint64_t bytes = chunk.frames * frame_bytes;
    const auto is_full = [&] {
        return disk_.room(sound.file_.parent_path()) < limits_.spared + bytes;
    };
    if (is_full()) {
        return fails(DiskState::full);
    }
    if (sound.open_ == nullptr) {
        sound.open_ = disk_.create(sound.file_);
        if (sound.open_ == nullptr) {
            return fails(DiskState::failing);
        }
        parts_->open.push_back(&sound);
        // From the start it is a file that can be read.
        sound.head_is_old_ = true;
    }
    const auto samples = std::as_bytes(std::span(chunk.samples)).first(bytes);
    if (!sound.open_->write(wav_head_bytes + chunk.at * frame_bytes,
                            {reinterpret_cast<const char*>(samples.data()), samples.size()})) {
        return fails(is_full() ? DiskState::full : DiskState::failing);
    }
    const bool first = sound.written_.load(std::memory_order_relaxed) == 0;
    sound.written_.store(chunk.at + chunk.frames, std::memory_order_release);
    sound.head_is_old_ = true;
    if (first && !put_head(sound)) {
        return fails(DiskState::failing);
    }
    if (chunk.last) {
        // The samples reach the disk before the head that says that they are there.
        if (!sound.open_->flush() || !put_head(sound) || !sound.open_->flush()) {
            return fails(DiskState::failing);
        }
        sound.open_.reset();
    }
    return true;
}

bool SoundRecorder::put_head(RecordedSound& sound)
{
    const std::string head =
        wav_head({.sample_rate = sample_rate_, .channels = sound.channels_, .bits = 32},
                 sound.written_.load(std::memory_order_relaxed), limits_.riff);
    if (!sound.open_->write(0, head)) {
        return false;
    }
    sound.head_is_old_ = false;
    sound.readable_.store(sound.written_.load(std::memory_order_relaxed),
                          std::memory_order_release);
    return true;
}

void SoundRecorder::refresh_files()
{
    for (RecordedSound* const sound : parts_->open) {
        // What fails here is tried again the next time, and what is written meanwhile tells.
        if (sound->head_is_old_ && sound->open_->flush()) {
            static_cast<void>(put_head(*sound));
        }
    }
}

// ---- The keeper ------------------------------------------------------------------

// A thread of its own, since the writer may stand still with the disk.
void SoundRecorder::keep_room()
{
    constexpr std::size_t at_once = 64; // before others have the mutex again
    Parts& parts = *parts_;
    const std::size_t most =
        std::min(limits_.memory / sizeof(RecordedChunk), Parts::most_chunks);
    std::unique_lock lock(parts.mutex);
    bool more = false;
    while (!parts.stopping) {
        parts.wake.wait_for(lock, more ? std::chrono::milliseconds(0) : limits_.round,
                            [&] { return parts.stopping; });
        std::size_t wanted = 0;
        for (const auto& sound : parts.sounds) {
            wanted += chunks_for(limits_.seconds, sample_rate_, sound->channels_);
        }
        const std::size_t empty = parts.empty_count.load(std::memory_order_relaxed);
        if (parts.sounds.empty()) {
            parts.take_back();
            parts.behind.store(false, std::memory_order_release);
            more = false;
            continue;
        }
        const std::size_t held = parts.chunks.size() - std::min(parts.chunks.size(), empty);
        parts.behind.store(held > parts.sounds.size() + wanted / 2, std::memory_order_release);
        more = (more || empty < wanted / 2) && empty < wanted && parts.chunks.size() < most;
        try {
            for (std::size_t n = 0; more && n < at_once && parts.chunks.size() < most; ++n) {
                parts.chunks.push_back(std::make_unique<RecordedChunk>());
                parts.empty_count.fetch_add(1, std::memory_order_relaxed);
                parts.empty.try_push(parts.chunks.back().get());
            }
        } catch (const std::bad_alloc&) {
            more = false;
        }
    }
}

} // namespace evenflow::engine
