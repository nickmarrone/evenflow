// SPDX-License-Identifier: AGPL-3.0-or-later

// Tempo and beat-length metadata in audio files, and fitting a clip from it
// (AUD-20). Every file is built here byte by byte from the published layouts
// of the formats; none holds audio that is decoded, since only the metadata
// is read.

#include "wav_writer.hpp"

#include <evenflow/engine/file_tempo.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using evenflow::engine::Anchor;
using evenflow::engine::FileTempo;
using evenflow::engine::fit_anchors_from_metadata;
using evenflow::engine::Project;
using evenflow::engine::read_file_tempo;
using evenflow::test::append_f32;
using evenflow::test::append_tag;
using evenflow::test::append_u16;
using evenflow::test::append_u32;
using evenflow::test::Bytes;
using evenflow::test::TempFolder;

namespace {

constexpr evenflow::engine::Tick quarter = evenflow::engine::ticks_per_quarter_note;

void append_be32(Bytes& bytes, std::uint32_t value)
{
    for (const int shift : {24, 16, 8, 0}) {
        bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffu));
    }
}

void append_syncsafe(Bytes& bytes, std::uint32_t value)
{
    for (const int shift : {21, 14, 7, 0}) {
        bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0x7fu));
    }
}

// The body of an "acid" chunk: flags, root note, two unused fields, beats,
// meter (denominator, numerator), tempo.
Bytes acid_body(std::uint32_t flags, std::uint32_t beats, float tempo)
{
    Bytes body;
    append_u32(body, flags);
    append_u16(body, 60);
    append_u16(body, 0x8000);
    append_f32(body, 0.0f);
    append_u32(body, beats);
    append_u16(body, 4);
    append_u16(body, 4);
    append_f32(body, tempo);
    return body;
}

Bytes mono_format()
{
    return evenflow::test::fmt_body({.channels = 1, .sample_rate = 44100, .bits_per_sample = 16});
}

// A mono 16-bit WAV file of `frames` silent frames with `extra` chunks
// between its format and its samples.
Bytes wav_with(std::vector<std::pair<std::string_view, Bytes>> extra, std::size_t frames = 8)
{
    Bytes body;
    append_tag(body, "WAVE");
    evenflow::test::append_chunk(body, "fmt ", mono_format());
    for (const auto& [id, chunk] : extra) {
        evenflow::test::append_chunk(body, id, chunk);
    }
    evenflow::test::append_chunk(body, "data", Bytes(frames * 2, 0));
    Bytes bytes;
    append_tag(bytes, "RIFF");
    append_u32(bytes, static_cast<std::uint32_t>(body.size()));
    bytes.insert(bytes.end(), body.begin(), body.end());
    return bytes;
}

// An ID3v2 tag of version `major` (3 or 4) with one text frame after another
// that is not ours, and padding.
Bytes id3_tag(std::string_view frame_id, std::string_view text, int major = 3,
              std::uint8_t encoding = 0)
{
    const auto frame_size = [major](Bytes& frame, std::uint32_t size) {
        if (major == 4) {
            append_syncsafe(frame, size);
        } else {
            append_be32(frame, size);
        }
    };
    Bytes frames;
    append_tag(frames, "TIT2");
    frame_size(frames, 6);
    frames.insert(frames.end(), {0, 0, 0, 'a', 'b', 'c', 'd', 'e'});
    append_tag(frames, frame_id);
    frame_size(frames, static_cast<std::uint32_t>(text.size() + 1));
    frames.push_back(0);
    frames.push_back(0);
    frames.push_back(encoding);
    append_tag(frames, text);
    frames.resize(frames.size() + 16, 0);

    Bytes tag;
    append_tag(tag, "ID3");
    tag.push_back(static_cast<std::uint8_t>(major));
    tag.push_back(0);
    tag.push_back(0);
    append_syncsafe(tag, static_cast<std::uint32_t>(frames.size()));
    tag.insert(tag.end(), frames.begin(), frames.end());
    return tag;
}

// A Vorbis comment block: vendor, then the comments.
Bytes vorbis_comments(const std::vector<std::string>& comments)
{
    Bytes body;
    const std::string vendor = "test";
    append_u32(body, static_cast<std::uint32_t>(vendor.size()));
    append_tag(body, vendor);
    append_u32(body, static_cast<std::uint32_t>(comments.size()));
    for (const auto& comment : comments) {
        append_u32(body, static_cast<std::uint32_t>(comment.size()));
        append_tag(body, comment);
    }
    return body;
}

Bytes flac_with(const Bytes& comments)
{
    Bytes bytes;
    append_tag(bytes, "fLaC");
    // A stream-info block (34 bytes) that is not the last, then the comments.
    bytes.insert(bytes.end(), {0, 0, 0, 34});
    bytes.resize(bytes.size() + 34, 0);
    bytes.push_back(0x80 | 4);
    bytes.push_back(static_cast<std::uint8_t>((comments.size() >> 16) & 0xffu));
    bytes.push_back(static_cast<std::uint8_t>((comments.size() >> 8) & 0xffu));
    bytes.push_back(static_cast<std::uint8_t>(comments.size() & 0xffu));
    bytes.insert(bytes.end(), comments.begin(), comments.end());
    return bytes;
}

// An Ogg page holding `body`. A page whose packet goes on in the next one
// holds whole 255-byte segments and no shorter one.
void append_ogg_page(Bytes& bytes, std::uint32_t sequence, const Bytes& body, bool ends_packet)
{
    append_tag(bytes, "OggS");
    bytes.push_back(0);
    bytes.push_back(sequence == 0 ? 2 : 0);
    bytes.resize(bytes.size() + 8, 0); // granule position
    append_u32(bytes, 1);              // serial number
    append_u32(bytes, sequence);
    append_u32(bytes, 0); // checksum, which the reader does not need
    Bytes lacing;
    std::size_t left = body.size();
    while (left >= 255) {
        lacing.push_back(255);
        left -= 255;
    }
    if (ends_packet) {
        lacing.push_back(static_cast<std::uint8_t>(left));
    }
    bytes.push_back(static_cast<std::uint8_t>(lacing.size()));
    bytes.insert(bytes.end(), lacing.begin(), lacing.end());
    bytes.insert(bytes.end(), body.begin(), body.end());
}

Bytes ogg_with(const Bytes& comments, bool split_comment_header)
{
    Bytes bytes;
    Bytes identification{1, 'v', 'o', 'r', 'b', 'i', 's'};
    identification.resize(30, 0);
    append_ogg_page(bytes, 0, identification, true);
    Bytes header{3, 'v', 'o', 'r', 'b', 'i', 's'};
    header.insert(header.end(), comments.begin(), comments.end());
    header.push_back(1); // the framing bit
    if (split_comment_header) {
        const Bytes first(header.begin(), header.begin() + 255);
        const Bytes second(header.begin() + 255, header.end());
        append_ogg_page(bytes, 1, first, false);
        append_ogg_page(bytes, 2, second, true);
    } else {
        append_ogg_page(bytes, 1, header, true);
    }
    return bytes;
}

Bytes aiff_with_id3(const Bytes& tag)
{
    Bytes body;
    append_tag(body, "AIFF");
    append_tag(body, "COMM");
    append_be32(body, 18);
    body.resize(body.size() + 18, 0);
    append_tag(body, "ID3 ");
    append_be32(body, static_cast<std::uint32_t>(tag.size()));
    body.insert(body.end(), tag.begin(), tag.end());
    if (tag.size() % 2 != 0) {
        body.push_back(0);
    }
    Bytes bytes;
    append_tag(bytes, "FORM");
    append_be32(bytes, static_cast<std::uint32_t>(body.size()));
    bytes.insert(bytes.end(), body.begin(), body.end());
    return bytes;
}

FileTempo tempo_of(const Bytes& bytes, const char* name = "file.wav")
{
    TempFolder folder;
    return read_file_tempo(folder.write(name, bytes));
}

} // namespace

TEST_CASE("A WAV file's tempo and beat count are read from its acid chunk", "[engine][AUD-20]")
{
    SECTION("tempo and beats")
    {
        const auto found = tempo_of(wav_with({{"acid", acid_body(0x04, 8, 96.0f)}}));
        REQUIRE(found.bpm);
        CHECK(*found.bpm == Catch::Approx(96.0));
        REQUIRE(found.beats);
        CHECK(*found.beats == Catch::Approx(8.0));
    }
    SECTION("with other chunks around it")
    {
        const auto found = tempo_of(wav_with(
            {{"LIST", Bytes(5, 'x')}, {"acid", acid_body(0x04, 0, 88.5f)}, {"smpl", Bytes(9, 0)}}));
        REQUIRE(found.bpm);
        CHECK(*found.bpm == Catch::Approx(88.5));
        CHECK_FALSE(found.beats);
    }
    SECTION("a beat count with no tempo")
    {
        const auto found = tempo_of(wav_with({{"acid", acid_body(0x04, 4, 0.0f)}}));
        CHECK_FALSE(found.bpm);
        REQUIRE(found.beats);
        CHECK(*found.beats == Catch::Approx(4.0));
    }
    SECTION("a one-shot says nothing about tempo")
    {
        const auto found = tempo_of(wav_with({{"acid", acid_body(0x01, 4, 120.0f)}}));
        CHECK_FALSE(found.bpm);
        CHECK_FALSE(found.beats);
    }
    SECTION("an implausible tempo is ignored")
    {
        CHECK_FALSE(tempo_of(wav_with({{"acid", acid_body(0x04, 0, 5.0f)}})).bpm);
        CHECK_FALSE(tempo_of(wav_with({{"acid", acid_body(0x04, 0, 5000.0f)}})).bpm);
        CHECK_FALSE(tempo_of(wav_with({{"acid", acid_body(0x04, 0, -90.0f)}})).bpm);
    }
    SECTION("a chunk too short to be one is ignored")
    {
        const auto found = tempo_of(wav_with({{"acid", Bytes(10, 1)}}));
        CHECK_FALSE(found.bpm);
        CHECK_FALSE(found.beats);
    }
    SECTION("a file with none")
    {
        const auto found = tempo_of(wav_with({}));
        CHECK_FALSE(found.bpm);
        CHECK_FALSE(found.beats);
    }
}

TEST_CASE("Tempo is read from ID3 tags in MP3, WAV and AIFF files", "[engine][AUD-20]")
{
    SECTION("MP3, ID3v2.3 and 2.4")
    {
        for (const int major : {3, 4}) {
            const auto found = tempo_of(id3_tag("TBPM", "128", major), "a.mp3");
            REQUIRE(found.bpm);
            CHECK(*found.bpm == Catch::Approx(128.0));
        }
    }
    SECTION("a fractional tempo, and UTF-16 text")
    {
        CHECK(*tempo_of(id3_tag("TBPM", "93.5", 3), "a.mp3").bpm == Catch::Approx(93.5));
        const std::string utf16("\xff\xfe"
                                "1\0"
                                "0\0"
                                "5\0",
                                8);
        const auto found = tempo_of(id3_tag("TBPM", utf16, 4, 1), "a.mp3");
        REQUIRE(found.bpm);
        CHECK(*found.bpm == Catch::Approx(105.0));
    }
    SECTION("other frames are not tempo")
    {
        CHECK_FALSE(tempo_of(id3_tag("TKEY", "128", 3), "a.mp3").bpm);
    }
    SECTION("text that is no number")
    {
        CHECK_FALSE(tempo_of(id3_tag("TBPM", "fast", 3), "a.mp3").bpm);
    }
    SECTION("a tag in a WAV file")
    {
        const auto found = tempo_of(wav_with({{"id3 ", id3_tag("TBPM", "140", 3)}}));
        REQUIRE(found.bpm);
        CHECK(*found.bpm == Catch::Approx(140.0));
    }
    SECTION("a tag in an AIFF file")
    {
        const auto found = tempo_of(aiff_with_id3(id3_tag("TBPM", "75", 3)), "a.aif");
        REQUIRE(found.bpm);
        CHECK(*found.bpm == Catch::Approx(75.0));
    }
}

TEST_CASE("Tempo is read from FLAC and Ogg Vorbis comments", "[engine][AUD-20]")
{
    SECTION("FLAC, whatever the case of the key")
    {
        for (const char* key : {"BPM=110", "bpm=110", "Bpm=110"}) {
            const auto found = tempo_of(flac_with(vorbis_comments({"ARTIST=x", key})), "a.flac");
            REQUIRE(found.bpm);
            CHECK(*found.bpm == Catch::Approx(110.0));
        }
    }
    SECTION("FLAC with no tempo, or a comment that is not one")
    {
        CHECK_FALSE(tempo_of(flac_with(vorbis_comments({"ARTIST=x"})), "a.flac").bpm);
        CHECK_FALSE(
            tempo_of(flac_with(vorbis_comments({"BPMX=110", "TITLE=BPM=100"})), "a.flac").bpm);
    }
    SECTION("Ogg Vorbis")
    {
        const auto found = tempo_of(ogg_with(vorbis_comments({"BPM=87.25"}), false), "a.ogg");
        REQUIRE(found.bpm);
        CHECK(*found.bpm == Catch::Approx(87.25));
    }
    SECTION("Ogg Vorbis with the comment header over two pages")
    {
        const std::vector<std::string> comments{std::string("COMMENT=") + std::string(300, 'z'),
                                                "BPM=101"};
        const auto found = tempo_of(ogg_with(vorbis_comments(comments), true), "a.ogg");
        REQUIRE(found.bpm);
        CHECK(*found.bpm == Catch::Approx(101.0));
    }
}

TEST_CASE("A file that cannot be read has no tempo and is no error", "[engine][AUD-20]")
{
    TempFolder folder;
    CHECK_FALSE(read_file_tempo(folder.path() / "missing.wav").bpm);
    CHECK_FALSE(tempo_of(Bytes{}, "empty.wav").bpm);
    CHECK_FALSE(tempo_of(Bytes{'n', 'o', 't', ' ', 'a', 'u', 'd', 'i', 'o', '!', '!', '!'}).bpm);
    // Cut short in the middle of a chunk, or with a size beyond the file.
    auto wav = wav_with({{"acid", acid_body(0x04, 8, 96.0f)}});
    wav.resize(50);
    CHECK_FALSE(tempo_of(wav).bpm);
    auto cut = id3_tag("TBPM", "128", 3);
    cut.resize(38); // in the middle of the TBPM frame
    CHECK_FALSE(tempo_of(cut, "a.mp3").bpm);
}

TEST_CASE("Anchors from metadata place the end from the tempo or the beat count",
          "[engine][AUD-20]")
{
    constexpr std::uint32_t rate = 44100;
    SECTION("a tempo: the end falls where the file's length says")
    {
        // 10 s at 90 BPM is exactly 15 beats.
        const auto fitted = fit_anchors_from_metadata(10 * rate, rate, {.bpm = 90.0, .beats = {}});
        REQUIRE(fitted);
        REQUIRE(fitted->anchors.size() == 2);
        CHECK(fitted->anchors[0] == Anchor{.sample = 0, .tick = 0});
        CHECK(fitted->anchors[1] == Anchor{.sample = 10 * rate, .tick = 15 * quarter});
        CHECK(fitted->source_tempo.bpm() == Catch::Approx(90.0));
    }
    SECTION("a length within half a percent of a whole number of beats snaps to it")
    {
        const auto frames = static_cast<std::size_t>(10.02 * rate);
        const auto fitted = fit_anchors_from_metadata(frames, rate, {.bpm = 90.0, .beats = {}});
        REQUIRE(fitted);
        CHECK(fitted->anchors[1].tick == 15 * quarter);
    }
    SECTION("a length well away from a beat is kept as it is")
    {
        const auto frames = static_cast<std::size_t>(10.3 * rate);
        const auto fitted = fit_anchors_from_metadata(frames, rate, {.bpm = 90.0, .beats = {}});
        REQUIRE(fitted);
        const double beats = static_cast<double>(frames) / rate * 90.0 / 60.0;
        CHECK(fitted->anchors[1].tick
              == static_cast<evenflow::engine::Tick>(std::llround(beats * quarter)));
    }
    SECTION("a beat count alone gives the tempo")
    {
        const auto fitted = fit_anchors_from_metadata(5 * rate, rate, {.bpm = {}, .beats = 8.0});
        REQUIRE(fitted);
        CHECK(fitted->anchors[1] == Anchor{.sample = 5 * rate, .tick = 8 * quarter});
        CHECK(fitted->source_tempo.bpm() == Catch::Approx(96.0));
    }
    SECTION("the tempo wins over the beat count")
    {
        const auto fitted = fit_anchors_from_metadata(10 * rate, rate, {.bpm = 90.0, .beats = 8.0});
        REQUIRE(fitted);
        CHECK(fitted->source_tempo.bpm() == Catch::Approx(90.0));
        CHECK(fitted->anchors[1].tick == 15 * quarter);
    }
    SECTION("nothing usable")
    {
        CHECK_FALSE(fit_anchors_from_metadata(10 * rate, rate, {}));
        CHECK_FALSE(fit_anchors_from_metadata(0, rate, {.bpm = 90.0, .beats = {}}));
        // 8 beats in 0.1 s would be 4800 BPM.
        CHECK_FALSE(fit_anchors_from_metadata(rate / 10, rate, {.bpm = {}, .beats = 8.0}));
    }
}

TEST_CASE("Importing fits from the file's tempo even when the bar guess would differ",
          "[engine][AUD-20]")
{
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()}; // 120 BPM
    const auto track = project.add_audio_track("Audio 1");

    // 7 s at 120 BPM is 3.5 bars, so the guess takes 4 bars (137 BPM). The
    // file says 100 BPM, which makes it 11.67 beats.
    const Bytes data(7 * 44100 * 2, 0);
    const auto with_tempo = evenflow::test::riff_wave(
        {{"fmt ", mono_format()}, {"acid", acid_body(0x04, 0, 100.0f)}, {"data", data}});
    const auto without = evenflow::test::riff_wave({{"fmt ", mono_format()}, {"data", data}});

    (void)project.import_audio_clip(track, 0, sources.write("tempo.wav", with_tempo), true);
    (void)project.import_audio_clip(track, 1, sources.write("plain.wav", without), true);
    const auto& tagged = *project.track(track).slots[0].clip.audio();
    const auto& guessed = *project.track(track).slots[1].clip.audio();

    CHECK(tagged.stretch);
    CHECK(tagged.loop);
    REQUIRE(tagged.anchors.size() == 2);
    CHECK(tagged.source_tempo.bpm() == Catch::Approx(100.0));
    CHECK(tagged.implied_tempo().bpm() == Catch::Approx(100.0).margin(0.05));

    REQUIRE(guessed.anchors.size() == 2);
    CHECK(guessed.anchors[1].tick == 4 * 4 * quarter);
    CHECK(guessed.source_tempo.bpm() != Catch::Approx(100.0).margin(1.0));

    // Without a fit, the file's tempo is not used.
    (void)project.import_audio_clip(track, 2, sources.write("tempo2.wav", with_tempo), false);
    CHECK(project.track(track).slots[2].clip.audio()->anchors.empty());
}

TEST_CASE("A file with metadata too odd to use falls back to the bar guess", "[engine][AUD-20]")
{
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    const auto track = project.add_audio_track("Audio 1");
    const Bytes data(8 * 44100 * 2, 0); // 4 bars at 120 BPM
    const auto wav = evenflow::test::riff_wave(
        {{"fmt ", mono_format()}, {"acid", acid_body(0x04, 0, 5000.0f)}, {"data", data}});
    (void)project.import_audio_clip(track, 0, sources.write("odd.wav", wav), true);
    const auto& clip = *project.track(track).slots[0].clip.audio();
    REQUIRE(clip.anchors.size() == 2);
    CHECK(clip.anchors[1].tick == 4 * 4 * quarter);
    CHECK(clip.source_tempo.bpm() == Catch::Approx(120.0));
}
