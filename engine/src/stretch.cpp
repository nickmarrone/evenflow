// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/stretch.hpp>

#include <evenflow/engine/beats.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace evenflow::engine {

FittedAnchors fit_anchors(std::size_t frames, std::uint32_t sample_rate, Tempo project_tempo,
                          const TimeSignature& signature)
{
    const double quarters_per_bar = static_cast<double>(signature.ticks_per_bar())
                                    / static_cast<double>(ticks_per_quarter_note);
    const double seconds = static_cast<double>(frames) / static_cast<double>(sample_rate);
    FittedAnchors at_project_tempo{.anchors = {Anchor{.sample = 0, .tick = 0}},
                                   .source_tempo = project_tempo};
    if (frames == 0) {
        return at_project_tempo;
    }
    // The bars the file lasts at the Project tempo: beyond 16 it is not a loop.
    if (seconds * project_tempo.bpm() / 60.0 / quarters_per_bar > max_guessed_bars) {
        return at_project_tempo;
    }
    int best_bars = 1;
    double best_distance = 0.0;
    double best_bpm = 0.0;
    for (const int bars : std::array{1, 2, 4, 8, 16}) {
        const double bpm = bars * quarters_per_bar * 60.0 / seconds;
        const double distance = std::abs(bpm - project_tempo.bpm());
        if (bars == 1 || distance < best_distance) {
            best_bars = bars;
            best_distance = distance;
            best_bpm = bpm;
        }
    }
    return FittedAnchors{
        .anchors = {Anchor{.sample = 0, .tick = 0},
                    Anchor{.sample = frames,
                           .tick = static_cast<Tick>(best_bars) * signature.ticks_per_bar()}},
        .source_tempo = Tempo::from_bpm(best_bpm)};
}

std::optional<FittedAnchors> fit_anchors_from_metadata(std::size_t frames,
                                                       std::uint32_t sample_rate,
                                                       const FileTempo& metadata)
{
    if (frames == 0 || sample_rate == 0) {
        return std::nullopt;
    }
    const double seconds = static_cast<double>(frames) / static_cast<double>(sample_rate);
    double bpm = 0.0;
    double beats = 0.0;
    if (metadata.bpm && *metadata.bpm > 0.0) {
        bpm = *metadata.bpm;
        beats = seconds * bpm / 60.0;
        const double whole = std::round(beats);
        if (whole >= 1.0 && std::abs(beats - whole) <= 0.005 * whole) {
            beats = whole;
        }
    } else if (metadata.beats && *metadata.beats > 0.0) {
        beats = *metadata.beats;
        bpm = beats * 60.0 / seconds;
    } else {
        return std::nullopt;
    }
    constexpr double min_bpm = Tempo::min_hundredths_of_bpm / 100.0;
    constexpr double max_bpm = Tempo::max_hundredths_of_bpm / 100.0;
    const auto end_tick =
        static_cast<Tick>(std::llround(beats * static_cast<double>(ticks_per_quarter_note)));
    if (bpm < min_bpm || bpm > max_bpm || end_tick <= 0) {
        return std::nullopt;
    }
    return FittedAnchors{
        .anchors = {Anchor{.sample = 0, .tick = 0}, Anchor{.sample = frames, .tick = end_tick}},
        .source_tempo = Tempo::from_bpm(bpm),
        .from = TempoFrom::file};
}

std::optional<FittedAnchors> fit_anchors_from_transients(std::span<const Transient> transients,
                                                         std::size_t heard, std::size_t frames,
                                                         std::uint32_t sample_rate,
                                                         Tempo project_tempo,
                                                         const TimeSignature& signature)
{
    if (frames == 0 || sample_rate == 0) {
        return std::nullopt;
    }
    constexpr double min_bpm = Tempo::min_hundredths_of_bpm / 100.0;
    constexpr double max_bpm = Tempo::max_hundredths_of_bpm / 100.0;
    const double quarters_per_bar = static_cast<double>(signature.ticks_per_bar())
                                    / static_cast<double>(ticks_per_quarter_note);
    const double seconds = static_cast<double>(frames) / static_cast<double>(sample_rate);
    std::optional<FittedAnchors> loop;
    double least = 0.0;
    for (const int bars : heard == frames ? std::vector{1, 2, 4, 8, 16} : std::vector<int>{}) {
        const double beats = bars * quarters_per_bar;
        const double bpm = beats * 60.0 / seconds;
        const double distance = std::abs(std::log(bpm / project_tempo.bpm()));
        if (bpm < min_bpm || bpm > max_bpm || (loop && distance >= least)
            || !fits_beats(transients, frames, sample_rate, beats)) {
            continue;
        }
        least = distance;
        loop = FittedAnchors{
            .anchors = {Anchor{.sample = 0, .tick = 0},
                        Anchor{.sample = frames,
                               .tick = static_cast<Tick>(bars) * signature.ticks_per_bar()}},
            .source_tempo = Tempo::from_bpm(bpm),
            .from = TempoFrom::loop};
    }
    if (loop) {
        return loop;
    }
    const auto found = find_tempo(transients, heard, sample_rate);
    if (!found || found->bpm < min_bpm || found->bpm > max_bpm) {
        return std::nullopt;
    }
    // Whole bars back from the first beat, as far as the file goes: an intro without a beat
    // belongs to the music too.
    const double beat = 60.0 / found->bpm * sample_rate;
    const double bar = beat * quarters_per_bar;
    const double downbeat = found->first_beat - std::floor(found->first_beat / bar) * bar;
    const double beats = std::floor((static_cast<double>(frames) - downbeat) / beat);
    if (beats < 1.0) {
        return std::nullopt;
    }
    return FittedAnchors{
        .anchors = {Anchor{.sample = static_cast<std::size_t>(std::llround(downbeat)), .tick = 0},
                    Anchor{.sample = std::min(
                               static_cast<std::size_t>(std::llround(downbeat + beats * beat)),
                               frames),
                           .tick = static_cast<Tick>(beats) * ticks_per_quarter_note}},
        .source_tempo = Tempo::from_bpm(found->bpm),
        .from = TempoFrom::transients,
        .sure = found->sure};
}

bool valid_anchors(std::span<const Anchor> anchors, std::size_t frames) noexcept
{
    if (anchors.empty() || anchors.back().sample > frames || anchors.front().tick < 0) {
        return false;
    }
    for (std::size_t n = 1; n < anchors.size(); ++n) {
        if (anchors[n].sample <= anchors[n - 1].sample || anchors[n].tick <= anchors[n - 1].tick) {
            return false;
        }
    }
    return true;
}

AnchorMap::AnchorMap(std::span<const Anchor> anchors, double frame_scale,
                     double fallback_frames_per_tick, std::uint32_t sample_rate)
{
    reserve(anchors.size());
    assign(anchors, frame_scale, fallback_frames_per_tick, sample_rate);
}

void AnchorMap::assign(std::span<const Anchor> anchors, double frame_scale,
                       double fallback_frames_per_tick, std::uint32_t sample_rate) noexcept
    EVENFLOW_REALTIME
{
    points_.clear();
    for (const Anchor& anchor : anchors) {
        points_.push_back(Point{.frame = static_cast<double>(anchor.sample) * frame_scale,
                                .tick = static_cast<double>(anchor.tick),
                                .frames_per_tick = fallback_frames_per_tick,
                                .own_frames_per_tick = fallback_frames_per_tick});
    }
    for (std::size_t n = 0; n + 1 < points_.size(); ++n) {
        const double ticks = points_[n + 1].tick - points_[n].tick;
        points_[n].frames_per_tick = (points_[n + 1].frame - points_[n].frame) / ticks;
        points_[n].own_frames_per_tick = points_[n].frames_per_tick;
        if (sample_rate == 0) {
            continue;
        }
        const Tempo tempo = Tempo::from_bpm(
            60.0 * sample_rate
            / (points_[n].frames_per_tick * static_cast<double>(ticks_per_quarter_note)));
        // That of the clip first: a short segment fits several.
        for (const double exact : {fallback_frames_per_tick, frames_per_tick(sample_rate, tempo)}) {
            const double reaches = points_[n].frame + ticks * exact;
            if (std::abs(reaches - points_[n + 1].frame) < frame_scale) {
                points_[n].own_frames_per_tick = exact;
                break;
            }
        }
    }
    // Past the last Anchor, the speed of the segment before it.
    if (points_.size() > 1) {
        points_.back().frames_per_tick = points_[points_.size() - 2].frames_per_tick;
        points_.back().own_frames_per_tick = points_[points_.size() - 2].own_frames_per_tick;
    }
}

const AnchorMap::Point& AnchorMap::point_at(double tick, std::size_t& hint) const noexcept
{
    const std::size_t last = points_.size() - 1;
    hint = std::min(hint, last);
    while (hint < last && points_[hint + 1].tick <= tick) {
        ++hint;
    }
    while (hint > 0 && points_[hint].tick > tick) {
        --hint;
    }
    return points_[hint];
}

double AnchorMap::frame_at(double tick, std::size_t& hint) const noexcept
{
    const Point& point = point_at(tick, hint);
    return point.frame + (tick - point.tick) * point.frames_per_tick;
}

double AnchorMap::own_frame_at(double tick, std::size_t& hint) const noexcept
{
    const Point& point = point_at(tick, hint);
    return point.frame + (tick - point.tick) * point.own_frames_per_tick;
}

double AnchorMap::own_frames_per_tick_at(double tick, std::size_t& hint) const noexcept
{
    return point_at(tick, hint).own_frames_per_tick;
}

double AnchorMap::tick_at(double frame) const noexcept
{
    std::size_t index = 0;
    while (index + 1 < points_.size() && points_[index + 1].frame <= frame) {
        ++index;
    }
    const Point& point = points_[index];
    return point.tick + (frame - point.frame) / point.frames_per_tick;
}

double AnchorMap::frames_per_tick_at(double tick, std::size_t& hint) const noexcept
{
    return point_at(tick, hint).frames_per_tick;
}

} // namespace evenflow::engine
