// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Sound that any stretch of can be read by itself, for what is played from the disk
// (DSK-1). The samples are, bit for bit, those that reading all of it gives.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string>

namespace evenflow::engine {

// May be read by several threads at once. Waits for the disk and allocates: never on the
// audio thread.
class SoundSource {
public:
    SoundSource() = default;
    virtual ~SoundSource() = default;
    SoundSource(const SoundSource&) = delete;
    SoundSource& operator=(const SoundSource&) = delete;
    SoundSource(SoundSource&&) = delete;
    SoundSource& operator=(SoundSource&&) = delete;

    [[nodiscard]] virtual std::uint32_t sample_rate() const noexcept = 0;
    [[nodiscard]] virtual std::size_t channel_count() const noexcept = 0; // 1 or 2
    [[nodiscard]] virtual std::size_t frames() const noexcept = 0;
    // Frames [first, first + count), which must be in it, into one buffer for each channel.
    // Throws AudioFileError if they cannot be read (any more).
    virtual void read(std::size_t first, std::size_t count,
                      std::span<float* const> into) const = 0;

    // What it is made from, if it is not a file itself: null for one.
    [[nodiscard]] virtual const SoundSource* made_from() const noexcept { return nullptr; }

    // Its file is now this one, with the same content: it was copied, moved or linked. If that
    // cannot be opened, it goes on with the one it has. Does nothing for what is not read from
    // the file itself.
    virtual void read_from([[maybe_unused]] const std::filesystem::path& file) const {}

    // Notes that it could not be read, and with it what it is made from (DSK-7).
    void give_up(const std::string& why) const;
    [[nodiscard]] bool given_up() const noexcept
    {
        return given_up_.load(std::memory_order_acquire);
    }
    // Why, in words for the user; empty if it was not.
    [[nodiscard]] std::string why() const;

private:
    mutable std::mutex mutex_;
    mutable std::string why_;
    mutable std::atomic<bool> given_up_{false};
};

// A WAV file, of which only the head is read here. Throws AudioFileError as
// read_audio_file() does.
[[nodiscard]] std::shared_ptr<const SoundSource> open_wav(const std::filesystem::path& path);

// `source` at another rate, as resample() gives it. Null for a pair of rates that is too odd
// to convert in parts: then it has to be converted whole.
[[nodiscard]] std::shared_ptr<const SoundSource>
at_rate(std::shared_ptr<const SoundSource> source, std::uint32_t target_rate);

// `source` from its end to its start, as reversed() gives it (AUD-51).
[[nodiscard]] std::shared_ptr<const SoundSource>
backwards(std::shared_ptr<const SoundSource> source);

} // namespace evenflow::engine
