// SPDX-License-Identifier: AGPL-3.0-or-later

// The decode cache (AUD-3). Layout under the cache folder:
//   decoded/<hash>.f32     "EVDC" 1, rate, channels, frames, then the samples
//                          of each channel in turn as 32-bit floats
//   overview/<hash>.peaks  "EVOV" 1, channels, peak count, then each channel's
//                          peaks as min, max floats
// Numbers are little-endian 32- or 64-bit; the float samples are stored as
// they are in memory on a little-endian machine.

#include <evenflow/engine/decode_cache.hpp>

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
#include <optional>
#include <fstream>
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
constexpr std::uint32_t entry_version = 1;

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

AudioData DecodeCache::load(const fs::path& file) const
{
    std::array<std::uint8_t, 12> head{};
    std::size_t got = 0;
    {
        std::ifstream in(file, std::ios::binary);
        if (!in) {
            detail::fail(file, "could not be opened.");
        }
        in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
        got = static_cast<std::size_t>(in.gcount());
    }
    const auto kind = detect_audio_file_kind(std::span(head).first(got));
    if (!kind || !is_compressed(*kind)) {
        return read_audio_file(file); // gives the message for a file that is no audio
    }

    const std::vector<std::uint8_t> bytes = detail::read_whole_file(file);
    const std::string hash = detail::sha256_hex(bytes);
    const fs::path entry = decoded_path(folder_, hash);
    std::optional<AudioData> cached;
    if (decode_audio(read_entry(entry), cached)) {
        return std::move(*cached);
    }
    AudioData audio = detail::decode_bytes(file, *kind, bytes);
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
