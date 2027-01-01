// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/midi_file.hpp>
#include <evenflow/engine/mpe_input.hpp>
#include <evenflow/engine/note_curves.hpp>
#include <evenflow/engine/path_text.hpp>


#include <array>
#include <bitset>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <utility>

namespace evenflow::engine {
namespace {

// Reads bytes from a track chunk, and says so if the chunk ends too soon.
class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    [[nodiscard]] bool at_end() const noexcept { return position_ >= bytes_.size(); }
    [[nodiscard]] std::size_t position() const noexcept { return position_; }

    std::uint8_t byte()
    {
        if (at_end()) {
            throw MidiFileError("the file ends in the middle of an event");
        }
        return bytes_[position_++];
    }

    [[nodiscard]] std::uint8_t peek() const
    {
        if (at_end()) {
            throw MidiFileError("the file ends in the middle of an event");
        }
        return bytes_[position_];
    }

    // A variable-length quantity: seven bits a byte, most significant first,
    // the high bit set on every byte but the last; at most four bytes.
    std::uint32_t variable_length()
    {
        std::uint32_t value = 0;
        for (int n = 0; n < 4; ++n) {
            const std::uint8_t next = byte();
            value = (value << 7) | (next & 0x7fU);
            if ((next & 0x80U) == 0) {
                return value;
            }
        }
        throw MidiFileError("an event has a time or length that is too long");
    }

    void skip(std::size_t count)
    {
        if (count > bytes_.size() - position_) {
            throw MidiFileError("the file ends in the middle of an event");
        }
        position_ += count;
    }

    // `count` bytes as text (a track name).
    std::string text(std::size_t count)
    {
        if (count > bytes_.size() - position_) {
            throw MidiFileError("the file ends in the middle of an event");
        }
        std::string result(reinterpret_cast<const char*>(bytes_.data() + position_), count);
        position_ += count;
        return result;
    }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t position_ = 0;
};

std::uint32_t big_endian(std::span<const std::uint8_t> bytes, std::size_t at, int count)
{
    std::uint32_t value = 0;
    for (int n = 0; n < count; ++n) {
        value = (value << 8) | bytes[at + static_cast<std::size_t>(n)];
    }
    return value;
}

// A note on its way: where it began, in file ticks, and how hard.
struct Pending {
    std::int64_t start = 0;
    std::uint8_t velocity = 0;
    std::vector<NoteCurves::Heard> expression{}; // from its start, in ticks of the Project
};

// A channel message of the file, at a file tick.
struct Timed {
    std::int64_t time = 0;
    MidiMessage message{};
};

// Whether a track that may be MPE is.
bool is_mpe(const std::vector<Timed>& events)
{
    std::bitset<16> with_notes;
    bool zone = false;
    std::array<int, 16> parameter{}; // the registered one that each channel sets
    parameter.fill(-1);
    for (const Timed& each : events) {
        const MidiMessage& message = each.message;
        const std::size_t channel = message.channel();
        if (message.is_note_on() && message.data2 > 0) {
            with_notes.set(channel);
        } else if (message.is_control_change() && message.data1 == 100) {
            parameter[channel] = message.data2;
        } else if (message.is_control_change() && message.data1 == 6) {
            zone = zone || (parameter[channel] == 6 && (channel == 0 || channel == 15));
        }
    }
    return zone || with_notes.count() > 1;
}

// How many notes of one pitch on one channel may be sounding at once; a file
// that never closes them all keeps only this many.
constexpr std::size_t max_open_per_key = 64;

MidiFileTrack read_track(std::span<const std::uint8_t> chunk, std::uint32_t division,
                         MidiFileNotes read_as)
{
    Reader reader(chunk);
    MidiFileTrack track;
    // Each channel and pitch has a queue of the notes on and not yet off: the
    // first off closes the first on.
    std::array<std::array<std::vector<Pending>, 128>, 16> open;
    std::vector<MidiNote> notes;
    ControllerTake controllers;
    std::vector<Timed> events;
    std::int64_t time = 0; // file ticks
    std::uint8_t running = 0;

    // File ticks (below 2^40) to ticks of the Project, rounded to the nearest.
    const auto scale = [division](std::int64_t file_ticks) {
        const std::int64_t numerator = file_ticks * ticks_per_quarter_note;
        return (numerator + division / 2) / division;
    };
    const auto close = [&](std::uint8_t channel, std::uint8_t pitch, std::int64_t at,
                           std::uint8_t release = MidiNote::usual_release) {
        auto& queue = open[channel][pitch];
        if (queue.empty()) {
            return; // an off for a note never on
        }
        const Pending began = std::move(queue.front());
        queue.erase(queue.begin());
        const Tick start = scale(began.start);
        const Tick end = scale(at);
        if (end > start) {
            notes.push_back(MidiNote{.pitch = pitch,
                                     .start = start,
                                     .length = end - start,
                                     .velocity = began.velocity,
                                     .release = release,
                                     .curves = NoteCurves::heard(began.expression)});
        }
    };

    while (!reader.at_end()) {
        const std::uint32_t delta = reader.variable_length();
        time += delta;
        if (time > std::int64_t{1} << 40) {
            throw MidiFileError("the file is longer than Evenflow can place");
        }
        std::uint8_t status = reader.peek();
        if (status >= 0x80) {
            reader.byte();
        } else if (running != 0) {
            status = running; // running status: the status byte is left out
        } else {
            throw MidiFileError("an event has no status byte");
        }

        if (status == 0xFF) { // meta event
            running = 0;
            const std::uint8_t type = reader.byte();
            const std::uint32_t length = reader.variable_length();
            if (type == 0x03 && track.name.empty()) {
                track.name = reader.text(length);
            } else {
                reader.skip(length);
            }
            if (type == 0x2F) {
                break; // end of track
            }
        } else if (status == 0xF0 || status == 0xF7) { // system exclusive
            running = 0;
            reader.skip(reader.variable_length());
        } else if (status >= 0xF0) {
            throw MidiFileError("an event has a status byte that does not belong in a file");
        } else {
            running = status;
            const std::uint8_t kind = status & 0xF0U;
            const std::uint8_t first = reader.byte();
            if (first >= 0x80) {
                throw MidiFileError("an event has a data byte with its high bit set");
            }
            std::uint8_t second = 0;
            if (kind != 0xC0 && kind != 0xD0) { // program change and pressure take one
                second = reader.byte();
                if (second >= 0x80) {
                    throw MidiFileError("an event has a data byte with its high bit set");
                }
            }
            events.push_back({time, MidiMessage{status, first, second}});
        }
    }

    const auto take = [&](std::int64_t at, const MidiMessage& message) {
        auto& queue = open[message.channel()][message.data1];
        if (message.is_note_on() && message.data2 != 0) {
            if (queue.size() < max_open_per_key) {
                queue.push_back(Pending{.start = at, .velocity = message.data2});
            }
        } else if (message.is_note_off() || message.is_note_on()) {
            close(message.channel(), message.data1, at,
                  message.is_note_off() ? message.data2 : MidiNote::usual_release);
        } else {
            controllers.add(scale(at), message);
        }
    };
    const auto express = [&](std::int64_t at, const NoteExpression& now, std::uint8_t channel) {
        if (auto& queue = open[channel][now.pitch]; !queue.empty()) {
            // How long a pause is goes by 120 BPM: a file may have any tempo, and seldom says.
            queue.back().expression.push_back(
                {.tick = scale(at) - scale(queue.back().start),
                 .seconds = static_cast<double>(at) / division / 2.0,
                 .now = now});
        }
    };
    MpeInput mpe(true);
    const bool by_channel = read_as == MidiFileNotes::mpe && is_mpe(events);
    for (const auto& [at, message] : events) {
        if (by_channel) {
            mpe.take(
                message, [&, when = at](const MidiMessage& each) { take(when, each); },
                [&, when = at](const NoteExpression& now, std::uint8_t channel) {
                    express(when, now, channel);
                });
        } else if (message.is_note_expression()) { // a key's own pressure
            express(at, {NoteExpressionKind::pressure, message.data1, message.data2 / 127.0},
                    message.channel());
        } else {
            take(at, message);
        }
    }

    // Notes the track never closed end where it does.
    for (std::uint8_t channel = 0; channel < 16; ++channel) {
        for (std::uint8_t pitch = 0; pitch < 128; ++pitch) {
            while (!open[channel][pitch].empty()) {
                close(channel, pitch, time);
            }
        }
    }
    normalize_notes(notes);
    track.notes = std::move(notes);
    track.controllers = controllers.curves();
    return track;
}

} // namespace

std::vector<MidiFileTrack> parse_midi_file(std::span<const std::uint8_t> bytes,
                                           MidiFileNotes notes)
{
    const auto is_tag = [&](std::size_t at, const char* tag) {
        return bytes.size() >= at + 4 && bytes[at] == static_cast<std::uint8_t>(tag[0])
               && bytes[at + 1] == static_cast<std::uint8_t>(tag[1])
               && bytes[at + 2] == static_cast<std::uint8_t>(tag[2])
               && bytes[at + 3] == static_cast<std::uint8_t>(tag[3]);
    };
    if (!is_tag(0, "MThd") || bytes.size() < 14) {
        throw MidiFileError("this is not a Standard MIDI File");
    }
    const std::uint32_t header_length = big_endian(bytes, 4, 4);
    if (header_length < 6 || bytes.size() < 8 + std::size_t{header_length}) {
        throw MidiFileError("the file's header is damaged");
    }
    const std::uint32_t format = big_endian(bytes, 8, 2);
    const std::uint32_t track_count = big_endian(bytes, 10, 2);
    const std::uint32_t division = big_endian(bytes, 12, 2);
    if (format > 2) {
        throw MidiFileError("the file's format (" + std::to_string(format) + ") is not 0, 1 or 2");
    }
    if ((division & 0x8000U) != 0) {
        throw MidiFileError("the file counts time in SMPTE frames, which Evenflow cannot read yet");
    }
    if (division == 0) {
        throw MidiFileError("the file's time division is zero");
    }

    std::vector<MidiFileTrack> tracks;
    std::size_t at = 8 + std::size_t{header_length};
    std::uint32_t seen = 0;
    // Chunks of other kinds are skipped, as the format asks; a file may carry
    // more or fewer tracks than its header says, and the bytes decide.
    while (bytes.size() >= at + 8) {
        const std::size_t length = big_endian(bytes, at + 4, 4);
        const std::size_t body = at + 8;
        // A chunk that claims more than the file has runs to its end.
        const std::size_t available = bytes.size() - body;
        const std::size_t size = length < available ? length : available;
        if (is_tag(at, "MTrk")) {
            ++seen;
            MidiFileTrack track = read_track(bytes.subspan(body, size), division, notes);
            if (!track.notes.empty()) {
                tracks.push_back(std::move(track));
            }
        }
        at = body + size;
    }
    if (seen == 0 && track_count != 0) {
        throw MidiFileError("the file holds no tracks");
    }
    return tracks;
}

std::vector<MidiFileTrack> read_midi_file(const std::filesystem::path& file, MidiFileNotes notes)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw MidiFileError("the file \"" + utf8(file) + "\" cannot be opened");
    }
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                          std::istreambuf_iterator<char>());
    return parse_midi_file(bytes, notes);
}

} // namespace evenflow::engine
