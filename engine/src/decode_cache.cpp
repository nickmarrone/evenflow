// SPDX-License-Identifier: AGPL-3.0-or-later

// The decode cache (AUD-3). Layout under the cache folder:
//   decoded/<hash>.f32     "EVDC" 1, rate, channels, frames, then the samples
//                          of each channel in turn as 32-bit floats
//   overview/<hash>.peaks  "EVOV" 1, channels, peak count, then each channel's
//                          peaks as min, max floats
//   transients/<hash>.hits "EVTR" 1, count, then a frame and a strength for each
// Numbers are little-endian 32- or 64-bit; the float samples are stored as
// they are in memory on a little-endian machine.

#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/sound_source.hpp>

#include "audio_file_internal.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <mutex>
#include <optional>
#include <new>
#include <random>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace evenflow::engine {
namespace {

namespace fs = std::filesystem;

static_assert(std::endian::native == std::endian::little,
              "the cache stores floats as they are in memory");

constexpr std::array<char, 4> decoded_magic{'E', 'V', 'D', 'C'};
constexpr std::array<char, 4> overview_magic{'E', 'V', 'O', 'V'};
constexpr std::array<char, 4> transients_magic{'E', 'V', 'T', 'R'};
constexpr std::uint32_t entry_version = 1;
// Raised when find_transients() finds others than before.
constexpr std::uint32_t transients_version = 1;
constexpr std::size_t transient_size = sizeof(std::uint64_t) + sizeof(float);

std::string environment(const char* name)
{
#ifdef _WIN32
    char* value = nullptr;
    std::size_t size = 0;
    std::string result;
    if (_dupenv_s(&value, &size, name) == 0 && value != nullptr) {
        result = value;
    }
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string();
#endif
}

class Writer {
public:
    void u32(std::uint32_t v) { raw(&v, sizeof v); }
    void u64(std::uint64_t v) { raw(&v, sizeof v); }
    void tag(const std::array<char, 4>& t) { raw(t.data(), t.size()); }
    void raw(const void* data, std::size_t size)
    {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        bytes_.insert(bytes_.end(), bytes, bytes + size);
    }
    [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept { return bytes_; }

private:
    std::vector<std::uint8_t> bytes_;
};

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}
    bool u32(std::uint32_t& v) { return raw(&v, sizeof v); }
    bool u64(std::uint64_t& v) { return raw(&v, sizeof v); }
    bool tag(const std::array<char, 4>& expected)
    {
        std::array<char, 4> got{};
        return raw(got.data(), got.size()) && got == expected;
    }
    bool raw(void* out, std::size_t size)
    {
        if (bytes_.size() - at_ < size) {
            return false;
        }
        std::memcpy(out, bytes_.data() + at_, size);
        at_ += size;
        return true;
    }
    [[nodiscard]] std::size_t left() const noexcept { return bytes_.size() - at_; }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t at_ = 0;
};

// Writes `bytes` to `target` by way of a uniquely named temporary file beside
// it, so a reader sees all of an entry or none, even with several writers.
// Returns false if it could not.
bool write_entry(const fs::path& target, const std::vector<std::uint8_t>& bytes)
{
    std::error_code error;
    fs::create_directories(target.parent_path(), error);
    if (error) {
        return false;
    }
    static std::atomic<std::uint64_t> counter{0};
    std::random_device random;
    fs::path temporary = target;
    temporary += "." + std::to_string(random()) + "-" + std::to_string(counter.fetch_add(1)) + ".part";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            out.close();
            fs::remove(temporary, error);
            return false;
        }
    }
    fs::rename(temporary, target, error);
    if (error) {
        fs::remove(temporary, error);
        return false;
    }
    return true;
}

// The bytes of an entry, or empty if there is none.
std::vector<std::uint8_t> read_entry(const fs::path& path)
{
    std::error_code error;
    if (!fs::is_regular_file(path, error)) {
        return {};
    }
    try {
        return detail::read_whole_file(path);
    } catch (const AudioFileError&) {
        return {};
    }
}

std::vector<std::uint8_t> encode_audio(const AudioData& audio)
{
    Writer w;
    w.tag(decoded_magic);
    w.u32(entry_version);
    w.u32(audio.sample_rate());
    w.u32(static_cast<std::uint32_t>(audio.channel_count()));
    w.u64(audio.frames());
    for (std::size_t c = 0; c < audio.channel_count(); ++c) {
        w.raw(audio.channel(c).data(), audio.frames() * sizeof(float));
    }
    return w.bytes();
}

// The audio of an entry, or nothing if it is damaged or not for this version.
bool decode_audio(const std::vector<std::uint8_t>& bytes, std::optional<AudioData>& out)
{
    Reader r(bytes);
    std::uint32_t version = 0;
    std::uint32_t rate = 0;
    std::uint32_t channels = 0;
    std::uint64_t frames = 0;
    if (!r.tag(decoded_magic) || !r.u32(version) || version != entry_version || !r.u32(rate)
        || !r.u32(channels) || !r.u64(frames) || rate == 0 || channels < 1 || channels > 2) {
        return false;
    }
    if (r.left() != frames * sizeof(float) * channels) {
        return false;
    }
    std::vector<std::vector<float>> data(channels);
    for (auto& channel : data) {
        channel.resize(static_cast<std::size_t>(frames));
        if (!r.raw(channel.data(), channel.size() * sizeof(float))) {
            return false;
        }
    }
    out.emplace(rate, std::move(data));
    return true;
}

fs::path decoded_path(const fs::path& folder, const std::string& hash)
{
    return folder / "decoded" / (hash + ".f32");
}

// The decoded copy of a file, one channel after the other.
class EntrySource final : public SoundSource {
public:
    EntrySource(fs::path path, std::uint32_t rate, std::size_t channels, std::size_t frames)
        : path_(std::move(path)), rate_(rate), channels_(channels), frames_(frames),
          in_(path_, std::ios::binary)
    {
    }
    static constexpr std::size_t head_bytes = 4 + 3 * sizeof(std::uint32_t) + sizeof(std::uint64_t);

    [[nodiscard]] std::uint32_t sample_rate() const noexcept override { return rate_; }
    [[nodiscard]] std::size_t channel_count() const noexcept override { return channels_; }
    [[nodiscard]] std::size_t frames() const noexcept override { return frames_; }

    void read(std::size_t first, std::size_t count, std::span<float* const> into) const override
    {
        const std::lock_guard lock(mutex_);
        for (std::size_t channel = 0; channel < into.size(); ++channel) {
            const auto bytes = static_cast<std::streamsize>(count * sizeof(float));
            in_.clear();
            in_.seekg(static_cast<std::streamoff>(
                head_bytes + (channel * frames_ + first) * sizeof(float)));
            in_.read(reinterpret_cast<char*>(into[channel]), bytes);
            if (in_.gcount() != bytes) {
                detail::fail(path_, "could not be read to the end.");
            }
        }
    }

private:
    fs::path path_;
    std::uint32_t rate_;
    std::size_t channels_;
    std::size_t frames_;
    mutable std::mutex mutex_;
    mutable std::ifstream in_;
};

// Null if there is none, or it is damaged or not for this version.
std::shared_ptr<const SoundSource> open_entry(const fs::path& path)
{
    std::vector<std::uint8_t> head(EntrySource::head_bytes);
    std::ifstream in(path, std::ios::binary);
    in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    Reader r(head);
    std::uint32_t version = 0;
    std::uint32_t rate = 0;
    std::uint32_t channels = 0;
    std::uint64_t frames = 0;
    std::error_code trouble;
    if (!in || !r.tag(decoded_magic) || !r.u32(version) || version != entry_version || !r.u32(rate)
        || !r.u32(channels) || !r.u64(frames) || rate == 0 || channels < 1 || channels > 2
        || fs::file_size(path, trouble) != head.size() + frames * channels * sizeof(float)) {
        return nullptr;
    }
    return std::make_shared<const EntrySource>(path, rate, channels,
                                               static_cast<std::size_t>(frames));
}

// The format of a file by its first bytes; null if it is none of ours. Throws AudioFileError
// if it cannot be opened.
std::optional<AudioFileKind> kind_of(const fs::path& file)
{
    std::array<std::uint8_t, 12> head{};
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        detail::fail(file, "could not be opened.");
    }
    in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    return detect_audio_file_kind(std::span(head).first(static_cast<std::size_t>(in.gcount())));
}

fs::path transients_path(const fs::path& folder, const std::string& hash)
{
    return folder / "transients" / (hash + ".hits");
}

fs::path overview_path(const fs::path& folder, const std::string& hash)
{
    return folder / "overview" / (hash + ".peaks");
}

} // namespace

DecodeCache::DecodeCache(fs::path folder) : folder_(std::move(folder)) {}

fs::path DecodeCache::default_folder()
{
    try {
#if defined(_WIN32)
        if (const std::string base = environment("LOCALAPPDATA"); !base.empty()) {
            return fs::path(base) / "Evenflow" / "Cache";
        }
#elif defined(__APPLE__)
        if (const std::string home = environment("HOME"); !home.empty()) {
            return fs::path(home) / "Library" / "Caches" / "Evenflow";
        }
#else
        if (const std::string base = environment("XDG_CACHE_HOME"); !base.empty()) {
            return fs::path(base) / "evenflow";
        }
        if (const std::string home = environment("HOME"); !home.empty()) {
            return fs::path(home) / ".cache" / "evenflow";
        }
#endif
        return fs::temp_directory_path() / "evenflow-cache";
    } catch (const fs::filesystem_error&) {
        return fs::path("evenflow-cache");
    }
}

std::string DecodeCache::content_hash(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        detail::fail(file, "could not be opened.");
    }
    detail::Sha256 hash;
    std::vector<std::uint8_t> block(1 << 16);
    while (in) {
        in.read(reinterpret_cast<char*>(block.data()), static_cast<std::streamsize>(block.size()));
        hash.update(std::span(block).first(static_cast<std::size_t>(in.gcount())));
    }
    if (!in.eof()) {
        detail::fail(file, "could not be read to the end.");
    }
    return hash.finish_hex();
}

std::string DecodeCache::known_hash(const fs::path& file) const
{
    std::error_code trouble;
    const auto size = fs::file_size(file, trouble);
    const auto changed = trouble ? fs::file_time_type{} : fs::last_write_time(file, trouble);
    const fs::path whole = trouble ? file : fs::absolute(file, trouble);
    if (trouble) {
        return content_hash(file); // which says what is wrong
    }
    // libc++ counts in 128 bits, of which it needs 64 for some centuries yet.
    const auto time = static_cast<long long>(changed.time_since_epoch().count());
    const std::string about = utf8(whole) + '\n' + std::to_string(size) + '\n'
                              + std::to_string(time);
    const fs::path entry =
        folder_ / "known"
        / detail::sha256_hex(std::vector<std::uint8_t>(about.begin(), about.end()));
    if (const auto known = read_entry(entry); known.size() == 64) {
        return {known.begin(), known.end()};
    }
    const std::string hash = content_hash(file);
    try {
        (void)write_entry(entry, {hash.begin(), hash.end()});
    } catch (const std::exception&) {
        // The cache is best effort.
    }
    return hash;
}

std::shared_ptr<const AudioData> DecodeCache::open(const fs::path& file,
                                                   const FromDisk& from_disk) const
{
    if (from_disk.reader) {
        const auto is_long = [&](const SoundSource& source) {
            return static_cast<double>(source.frames())
                   > from_disk.longer_than * static_cast<double>(source.sample_rate());
        };
        const auto kind = kind_of(file);
        if (kind == AudioFileKind::wav) {
            if (auto source = open_wav(file); is_long(*source)) {
                return std::make_shared<const AudioData>(std::move(source), from_disk.reader);
            }
        } else if (kind) {
            const std::string hash = known_hash(file);
            const fs::path entry = decoded_path(folder_, hash);
            auto source = open_entry(entry);
            std::shared_ptr<const AudioData> audio;
            if (!source) {
                audio = std::make_shared<const AudioData>(
                    decoded(file, *kind, detail::read_whole_file(file), hash));
                source = open_entry(entry);
            }
            if (source && is_long(*source)) {
                return std::make_shared<const AudioData>(std::move(source), from_disk.reader);
            }
            if (audio) {
                return audio;
            }
        }
    }
    return std::make_shared<const AudioData>(load(file));
}

AudioData DecodeCache::load(const fs::path& file) const
{
    const auto kind = kind_of(file);
    if (!kind || !is_compressed(*kind)) {
        return read_audio_file(file); // gives the message for a file that is no audio
    }

    const std::vector<std::uint8_t> bytes = detail::read_whole_file(file);
    return decoded(file, *kind, bytes, detail::sha256_hex(bytes));
}

AudioData DecodeCache::decoded(const fs::path& file, AudioFileKind kind,
                               std::span<const std::uint8_t> bytes, const std::string& hash) const
{
    const fs::path entry = decoded_path(folder_, hash);
    std::optional<AudioData> cached;
    if (decode_audio(read_entry(entry), cached)) {
        return std::move(*cached);
    }
    AudioData audio = detail::decode_bytes(file, kind, bytes);
    try {
        (void)write_entry(entry, encode_audio(audio));
    } catch (const std::exception&) {
        // The cache is best effort.
    }
    return audio;
}

bool DecodeCache::load_overview(const std::string& hash, WaveformOverview& overview) const
{
    const std::vector<std::uint8_t> bytes = read_entry(overview_path(folder_, hash));
    Reader r(bytes);
    std::uint32_t version = 0;
    std::uint32_t channels = 0;
    std::uint64_t count = 0;
    if (!r.tag(overview_magic) || !r.u32(version) || version != entry_version || !r.u32(channels)
        || !r.u64(count) || channels != overview.channel_count() || count != overview.peak_count()
        || r.left() != count * channels * sizeof(Peak)) {
        return false;
    }
    std::vector<Peak> peaks(static_cast<std::size_t>(count) * channels);
    if (!r.raw(peaks.data(), peaks.size() * sizeof(Peak))) {
        return false;
    }
    return overview.restore(peaks);
}

bool DecodeCache::load_transients(const std::string& hash, FoundTransients& transients) const
{
    const std::vector<std::uint8_t> bytes = read_entry(transients_path(folder_, hash));
    Reader r(bytes);
    std::uint32_t version = 0;
    std::uint64_t count = 0;
    if (!r.tag(transients_magic) || !r.u32(version) || version != transients_version
        || !r.u64(count) || r.left() / transient_size != count || r.left() % transient_size != 0) {
        return false;
    }
    std::vector<Transient> all(static_cast<std::size_t>(count));
    for (Transient& each : all) {
        std::uint64_t frame = 0;
        if (!r.u64(frame) || !r.raw(&each.strength_db, sizeof each.strength_db)) {
            return false;
        }
        each.frame = static_cast<std::size_t>(frame);
    }
    transients.set(std::move(all));
    return true;
}

void DecodeCache::store_transients(const std::string& hash,
                                   const FoundTransients& transients) const noexcept
{
    try {
        if (!transients.complete()) {
            return;
        }
        Writer w;
        w.tag(transients_magic);
        w.u32(transients_version);
        w.u64(transients.all().size());
        for (const Transient& each : transients.all()) {
            w.u64(each.frame);
            w.raw(&each.strength_db, sizeof each.strength_db);
        }
        (void)write_entry(transients_path(folder_, hash), w.bytes());
    } catch (...) {
        // The cache is best effort.
    }
}

void DecodeCache::store_overview(const std::string& hash,
                                 const WaveformOverview& overview) const noexcept
{
    try {
        if (!overview.complete()) {
            return;
        }
        Writer w;
        w.tag(overview_magic);
        w.u32(entry_version);
        w.u32(static_cast<std::uint32_t>(overview.channel_count()));
        w.u64(overview.peak_count());
        w.raw(overview.peaks().data(), overview.peaks().size() * sizeof(Peak));
        (void)write_entry(overview_path(folder_, hash), w.bytes());
    } catch (...) {
        // The cache is best effort.
    }
}

} // namespace evenflow::engine
