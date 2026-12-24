// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/file_tempo.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/settings.hpp>
#include <evenflow/engine/transients.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

// How a stretched clip changes speed (AUD-30).
enum class StretchMode : std::uint8_t {
    // Speed and pitch change together, like tape.
    repitch,
    // Time and pitch change independently, through Rubber Band (ADR 0009).
    high_quality,
    // The clip is cut, and each slice plays at its own speed from its position (AUD-61).
    slices,
};

inline constexpr std::array<SettingWord<StretchMode>, 3> stretch_mode_words{
    {{StretchMode::repitch, "repitch"},
     {StretchMode::high_quality, "high_quality"},
     {StretchMode::slices, "slices"}}};

// Where Slices cuts a clip (AUD-62): at its transients, or at every such note.
enum class CutAt : std::uint8_t { transients, quarter, eighth, sixteenth, thirty_second };
inline constexpr std::array<SettingWord<CutAt>, 5> cut_at_words{
    {{CutAt::transients, "transients"},
     {CutAt::quarter, "1/4"},
     {CutAt::eighth, "1/8"},
     {CutAt::sixteenth, "1/16"},
     {CutAt::thirty_second, "1/32"}}};
// The length of that note; 0 for the transients.
[[nodiscard]] constexpr Tick ticks_of(CutAt cut) noexcept
{
    return cut == CutAt::transients ? 0
                                    : 2 * ticks_per_quarter_note / (Tick{1} << static_cast<int>(cut));
}

// How a clip plays in Slices.
struct SliceSettings {
    static constexpr double least_length = 0.01;
    CutAt cut_at = CutAt::transients;
    double length = 1.0; // of each slice, a share of its time from least_length to 1 (AUD-63)
    // Whether the end of a slice goes back and forth until the next one, or it is silent.
    bool fill = true;
    friend bool operator==(const SliceSettings&, const SliceSettings&) noexcept = default;
};

// Whether a clip in `mode` can be transposed: its pitch does not hang on its speed (AUD-30).
[[nodiscard]] constexpr bool moves_pitch_alone(StretchMode mode) noexcept
{
    return mode != StretchMode::repitch;
}

// An Anchor ties a frame of the clip's file to a musical position in the clip
// (AUD-21). Between two Anchors the audio is stretched evenly.
struct Anchor {
    std::size_t sample = 0; // frame of the source file, at its own sample rate
    Tick tick = 0;          // position in the clip, from 0
    friend constexpr bool operator==(const Anchor&, const Anchor&) noexcept = default;
};

// Where the tempo of a clip's audio comes from (AUD-54).
enum class TempoFrom : std::uint8_t {
    unknown,    // a clip from before this was kept
    file,       // what the file says itself
    loop,       // the file is a clean loop of so many bars
    transients, // they tell it
    length,     // the bars whose tempo is nearest to the Project's
    recording,  // it was recorded at it
    user,
};
inline constexpr std::array<SettingWord<TempoFrom>, 7> tempo_from_words{
    {{TempoFrom::unknown, "unknown"},
     {TempoFrom::file, "file"},
     {TempoFrom::loop, "loop"},
     {TempoFrom::transients, "transients"},
     {TempoFrom::length, "length"},
     {TempoFrom::recording, "recording"},
     {TempoFrom::user, "user"}}};

// The most bars a clip is guessed to hold (AUD-20).
inline constexpr int max_guessed_bars = 16;

// What AUD-20 finds for a file with no tempo of its own.
struct FittedAnchors {
    std::vector<Anchor> anchors; // never empty
    // The tempo the file is read to have: the bar count's, or, for a file
    // longer than 16 bars, the Project's.
    Tempo source_tempo;
    TempoFrom from = TempoFrom::length;
    bool sure = true;
};

// Fits a file by its transients (AUD-54, AUD-56): as a clean loop of 1, 2, 4, 8 or 16 bars that
// they fit, the one whose tempo is nearest to `project_tempo`; otherwise by the tempo that they
// tell, with an Anchor at the first downbeat of the file and one at its last beat. Nothing if
// they tell none. `sure` is false if what they tell does not hold all along; it is then only
// for saying so.
// `heard`: how much of the file, from its start, they are of.
[[nodiscard]] std::optional<FittedAnchors>
fit_anchors_from_transients(std::span<const Transient> transients, std::size_t heard,
                            std::size_t frames, std::uint32_t sample_rate, Tempo project_tempo,
                            const TimeSignature& signature);

// Fits a file of `frames` frames at `sample_rate` to the Project (AUD-20):
// assuming a clean loop of 1, 2, 4, 8 or 16 bars of `signature`, takes the bar
// count whose tempo is closest to `project_tempo` (the smaller on a tie), and
// places one Anchor at the start and one at the end. A file longer than 16
// bars at the Project tempo, or an empty one, gets a single Anchor at the
// start and plays at the Project tempo.
[[nodiscard]] FittedAnchors fit_anchors(std::size_t frames, std::uint32_t sample_rate,
                                        Tempo project_tempo, const TimeSignature& signature);

// Fits a file to the tempo or beat length its own metadata gives (AUD-20),
// placing one Anchor at the start and one at the end. With a tempo, the end
// is where the file's length falls at that tempo, moved to a whole beat if it
// is within half a percent of one; with only a beat count, the end is that
// many beats and the tempo follows from the length. A tempo wins over a beat
// count. Nothing if `metadata` has neither, the file is empty, or the beat
// count implies a tempo outside the Tempo range.
[[nodiscard]] std::optional<FittedAnchors>
fit_anchors_from_metadata(std::size_t frames, std::uint32_t sample_rate, const FileTempo& metadata);

// Whether `anchors` are valid for a file of `frames` frames: at least one, with
// frames and ticks that strictly increase from 0 up, the frames inside the file.
[[nodiscard]] bool valid_anchors(std::span<const Anchor> anchors, std::size_t frames) noexcept;

// The frames of a file at `sample_rate` that last one tick at `tempo`.
[[nodiscard]] constexpr double frames_per_tick(std::uint32_t sample_rate, Tempo tempo) noexcept
{
    return static_cast<double>(sample_rate) * 60.0
           / (tempo.bpm() * static_cast<double>(ticks_per_quarter_note));
}

// Converts between a position in the clip (ticks) and a frame of the audio
// through Anchors. Outside the first and last Anchor it carries on at the
// speed of the nearest segment; with a single Anchor, at
// `fallback_frames_per_tick`.
//
// Built on the UI thread; the lookups never allocate.
class AnchorMap {
public:
    // `frame_scale` turns the Anchors' frames into the audio's own (the
    // audio's sample rate over the file's, when the engine plays a converted
    // copy).
    // With the audio's sample rate, a segment that fits a tempo of 0.01 BPM steps to within a
    // frame of the file has just that as its own: its Anchors are whole frames, and could not
    // say so more exactly.
    AnchorMap(std::span<const Anchor> anchors, double frame_scale, double fallback_frames_per_tick,
              std::uint32_t sample_rate = 0);
    // The audio thread puts others in their place, for which reserve() has made room.
    void assign(std::span<const Anchor> anchors, double frame_scale,
                double fallback_frames_per_tick, std::uint32_t sample_rate) noexcept
        EVENFLOW_REALTIME;
    void reserve(std::size_t anchors) { points_.reserve(anchors); }

    // The frame playing at `tick`. `hint` is the segment the last call found;
    // keep it between calls and a steadily moving tick costs next to nothing.
    [[nodiscard]] double frame_at(double tick, std::size_t& hint) const noexcept;
    // The tick at which `frame` plays.
    [[nodiscard]] double tick_at(double frame) const noexcept;
    // The frames that last one tick at `tick`: the speed of its segment.
    [[nodiscard]] double frames_per_tick_at(double tick, std::size_t& hint) const noexcept;

    // The same at the segment's own tempo, for a clip that is played directly at it (AUD-32).
    // Stretched, it goes from Anchor to Anchor, or a loop would drift by what is between them.
    [[nodiscard]] double own_frame_at(double tick, std::size_t& hint) const noexcept;
    [[nodiscard]] double own_frames_per_tick_at(double tick, std::size_t& hint) const noexcept;

    friend bool operator==(const AnchorMap&, const AnchorMap&) noexcept = default;

private:
    struct Point {
        double frame = 0.0;
        double tick = 0.0;
        double frames_per_tick = 0.0; // of the segment starting here
        double own_frames_per_tick = 0.0;

        friend bool operator==(const Point&, const Point&) noexcept = default;
    };
    // The segment that has `tick`.
    [[nodiscard]] const Point& point_at(double tick, std::size_t& hint) const noexcept;

    std::vector<Point> points_;
};

} // namespace evenflow::engine
