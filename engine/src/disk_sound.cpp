// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/disk_sound.hpp>

#include <evenflow/engine/audio_file.hpp>

#include <algorithm>
#include <new>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace evenflow::engine {

// ---- AddressRange -----------------------------------------------------------

AddressRange::AddressRange(std::size_t bytes) : bytes_(bytes)
{
#if defined(_WIN32)
    data_ = static_cast<std::byte*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE, PAGE_READWRITE));
    if (data_ == nullptr) {
        throw std::bad_alloc();
    }
#else
#if defined(MAP_NORESERVE)
    constexpr int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
#else
    constexpr int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#endif
    void* const at = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, flags, -1, 0);
    if (at == MAP_FAILED) {
        throw std::bad_alloc();
    }
    data_ = static_cast<std::byte*>(at);
#endif
}

AddressRange::~AddressRange()
{
    if (data_ != nullptr) {
#if defined(_WIN32)
        VirtualFree(data_, 0, MEM_RELEASE);
#else
        munmap(data_, bytes_);
#endif
    }
}

AddressRange::AddressRange(AddressRange&& other) noexcept
    : data_(std::exchange(other.data_, nullptr)), bytes_(std::exchange(other.bytes_, 0))
{
}

AddressRange& AddressRange::operator=(AddressRange&& other) noexcept
{
    std::swap(data_, other.data_);
    std::swap(bytes_, other.bytes_);
    return *this;
}

void AddressRange::fill([[maybe_unused]] std::size_t from, [[maybe_unused]] std::size_t bytes) const
{
#if defined(_WIN32)
    if (VirtualAlloc(data_ + from, bytes, MEM_COMMIT, PAGE_READWRITE) == nullptr) {
        throw std::bad_alloc();
    }
#endif
    // Elsewhere the first write does it.
}

void AddressRange::empty(std::size_t from, std::size_t bytes) const noexcept
{
#if defined(_WIN32)
    VirtualFree(data_ + from, bytes, MEM_DECOMMIT);
#elif defined(__linux__)
    madvise(data_ + from, bytes, MADV_DONTNEED);
#else
    // New pages in place of the old: elsewhere the advice alone gives nothing back.
    mmap(data_ + from, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1,
         0);
#endif
}

// ---- SoundSource -------------------------------------------------------------

void SoundSource::give_up(const std::string& why) const
{
    for (const SoundSource* source = this; source != nullptr; source = source->made_from()) {
        const std::lock_guard lock(source->mutex_);
        if (source->why_.empty()) {
            source->why_ = why;
        }
        source->given_up_.store(true, std::memory_order_release);
    }
}

std::string SoundSource::why() const
{
    const std::lock_guard lock(mutex_);
    return why_;
}

// ---- DiskSound --------------------------------------------------------------

namespace {

constexpr std::size_t part_bytes = DiskSound::part_frames * sizeof(float);

} // namespace

DiskSound::DiskSound(std::shared_ptr<const SoundSource> source)
    : source_(std::move(source)),
      channels_(source_->channel_count()),
      frames_(source_->frames()),
      parts_(std::max<std::size_t>((frames_ + part_frames - 1) / part_frames, 1)),
      states_(std::make_unique<std::atomic<std::uint32_t>[]>(parts_)),
      asked_(std::make_unique<Asked[]>((parts_ + 63) / 64))
{
    for (std::size_t channel = 0; channel < channels_; ++channel) {
        memory_[channel] = AddressRange(parts_ * part_bytes);
        samples_[channel] = reinterpret_cast<float*>(memory_[channel].data());
    }
}

bool DiskSound::hold(std::size_t first, std::size_t end) const noexcept EVENFLOW_REALTIME
{
    const std::size_t from = std::min(first, frames_) / part_frames;
    const std::size_t to = first < end ? parts_to(end) : from;
    for (std::size_t part = from; part < to; ++part) {
        // Counted first: a part that is there and held cannot go any more.
        if ((states_[part].fetch_add(1, std::memory_order_acquire) & there) == 0) {
            for (std::size_t held = from; held <= part; ++held) {
                states_[held].fetch_sub(1, std::memory_order_release);
            }
            return false;
        }
    }
    return true;
}

void DiskSound::release(std::size_t first, std::size_t end) const noexcept EVENFLOW_REALTIME
{
    const std::size_t from = std::min(first, frames_) / part_frames;
    const std::size_t to = first < end ? parts_to(end) : from;
    for (std::size_t part = from; part < to; ++part) {
        states_[part].fetch_sub(1, std::memory_order_release);
    }
}

void DiskSound::want(std::size_t first, std::size_t end, bool now) const noexcept EVENFLOW_REALTIME
{
    const std::size_t from = std::min(first, frames_) / part_frames;
    const std::size_t to = first < end ? parts_to(end) : from;
    for (std::size_t part = from; part < to; ++part) {
        Asked& asked = asked_[part / 64];
        std::atomic<std::uint64_t>& bits = now ? asked.now : asked.ahead;
        const std::uint64_t bit = std::uint64_t{1} << (part % 64);
        if ((bits.load(std::memory_order_relaxed) & bit) == 0) {
            bits.fetch_or(bit, std::memory_order_release);
        }
    }
}

void DiskSound::hold_now(std::size_t first, std::size_t end) const
{
    const std::size_t from = std::min(first, frames_) / part_frames;
    const std::size_t to = first < end ? parts_to(end) : from;
    const std::lock_guard lock(mutex_);
    for (std::size_t part = from; part < to; ++part) {
        if ((states_[part].load(std::memory_order_acquire) & there) == 0) {
            try {
                bring(part, Clock::now());
            } catch (const std::exception& problem) {
                give_up(problem.what());
                throw;
            }
        }
    }
    (void)hold(first, end); // nothing goes while the lock is held
}

void DiskSound::give_up(const char* why) const
{
    failure_ = why;
    source_->give_up(failure_);
    failed_.store(true, std::memory_order_release);
}

std::string DiskSound::failure() const
{
    const std::lock_guard lock(mutex_);
    return failure_;
}

std::size_t DiskSound::bytes() const noexcept
{
    return loaded_count_.load(std::memory_order_relaxed) * channels_ * part_bytes;
}

void DiskSound::note_asked(Clock::time_point now) const
{
    for (std::size_t word = 0; word < (parts_ + 63) / 64; ++word) {
        const auto take = [&](std::atomic<std::uint64_t>& bits, std::vector<std::size_t>& wanted) {
            if (bits.load(std::memory_order_relaxed) == 0) {
                return;
            }
            std::uint64_t asked = bits.exchange(0, std::memory_order_acquire);
            for (std::size_t part = word * 64; asked != 0; ++part, asked >>= 1U) {
                if ((asked & 1U) == 0) {
                    continue;
                }
                if ((states_[part].load(std::memory_order_relaxed) & there) != 0) {
                    std::ranges::find(loaded_, part, &Loaded::part)->wanted = now;
                } else if (std::ranges::find(wanted, part) == wanted.end()) {
                    wanted.push_back(part);
                }
            }
        };
        take(asked_[word].now, now_);
        take(asked_[word].ahead, ahead_);
    }
}

void DiskSound::bring(std::size_t part, Clock::time_point now) const
{
    const std::size_t first = part * part_frames;
    std::array<float*, 2> into{};
    for (std::size_t channel = 0; channel < channels_; ++channel) {
        memory_[channel].fill(part * part_bytes, part_bytes);
        into[channel] = samples_[channel] + first;
    }
    loaded_.reserve(loaded_.size() + 1);
    source_->read(first, std::min(part_frames, frames_ - first),
                  std::span<float* const>(into).first(channels_));
    loaded_.push_back({.part = part, .wanted = now});
    loaded_count_.fetch_add(1, std::memory_order_relaxed);
    states_[part].fetch_or(there, std::memory_order_release);
}

bool DiskSound::bring_one(bool needed_now, Clock::time_point now) const
{
    const std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock() || failed()) {
        return false;
    }
    note_asked(now);
    for (std::vector<std::size_t>* const wanted : {&now_, needed_now ? nullptr : &ahead_}) {
        while (wanted != nullptr && !wanted->empty()) {
            const std::size_t part = wanted->front();
            wanted->erase(wanted->begin());
            if ((states_[part].load(std::memory_order_relaxed) & there) != 0) {
                continue; // it came meanwhile
            }
            try {
                bring(part, now);
            } catch (const std::exception& problem) {
                give_up(problem.what());
                return false;
            }
            return true;
        }
    }
    return false;
}

void DiskSound::let_go(Clock::time_point before) const
{
    const std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) {
        return;
    }
    std::erase_if(loaded_, [&](const Loaded& each) {
        std::uint32_t free = there;
        if (each.wanted >= before
            || !states_[each.part].compare_exchange_strong(free, 0, std::memory_order_acq_rel)) {
            return false; // it is held, or was asked for
        }
        for (std::size_t channel = 0; channel < channels_; ++channel) {
            memory_[channel].empty(each.part * part_bytes, part_bytes);
        }
        loaded_count_.fetch_sub(1, std::memory_order_relaxed);
        return true;
    });
}

// ---- DiskReader -------------------------------------------------------------

DiskReader::DiskReader() = default;

DiskReader::~DiskReader()
{
    {
        const std::lock_guard lock(mutex_);
        ends_ = true;
    }
    changed_.notify_all();
    for (std::thread& thread : threads_) {
        thread.join();
    }
}

void DiskReader::add(const std::shared_ptr<const DiskSound>& sound)
{
    const std::lock_guard lock(mutex_);
    std::erase_if(sounds_, [](const auto& each) { return each.expired(); });
    sounds_.push_back(sound);
    while (threads_.size() < thread_count) {
        threads_.emplace_back([this] { run(); });
    }
    changed_.notify_all();
}

std::vector<std::shared_ptr<const DiskSound>> DiskReader::sounds()
{
    std::vector<std::shared_ptr<const DiskSound>> all;
    const std::lock_guard lock(mutex_);
    all.reserve(sounds_.size());
    for (const std::weak_ptr<const DiskSound>& each : sounds_) {
        if (auto sound = each.lock()) {
            all.push_back(std::move(sound));
        }
    }
    if (!all.empty()) {
        std::ranges::rotate(all, all.begin() + static_cast<std::ptrdiff_t>(next_++ % all.size()));
    }
    return all;
}

void DiskReader::run()
{
    using namespace std::chrono_literals;
    auto looked = DiskSound::Clock::now(); // for what can go
    while (true) {
        bool brought = false;
        {
            const auto all = sounds();
            const auto now = DiskSound::Clock::now();
            // What is needed now of every sound comes before what is not yet of any.
            for (const bool needed_now : {true, false}) {
                for (const std::shared_ptr<const DiskSound>& sound : all) {
                    brought = sound->bring_one(needed_now, now) || brought;
                }
                if (brought) {
                    break;
                }
            }
            if (now - looked > 1s) {
                looked = now;
                for (const std::shared_ptr<const DiskSound>& sound : all) {
                    sound->let_go(now - stays);
                }
            }
        }
        std::unique_lock lock(mutex_);
        if (ends_) {
            return;
        }
        if (sounds_.empty()) {
            changed_.wait(lock);
        } else if (!brought) {
            changed_.wait_for(lock, 5ms);
        }
        if (ends_) {
            return;
        }
    }
}

} // namespace evenflow::engine
