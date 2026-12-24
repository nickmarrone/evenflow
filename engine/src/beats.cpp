// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/beats.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

namespace evenflow::engine {
namespace {

// Tempos are looked for in this range; what is outside is half or double one in it.
constexpr double slowest = 60.0;
constexpr double fastest = 200.0;
constexpr double usual = 120.0;
// The step of the times that a beat can be at, in seconds.
constexpr double step = 0.004;
// How far from a beat a transient can be and still tell it, in seconds.
constexpr double reach = 0.03;
// The least number of transients that tell a tempo.
constexpr std::size_t fewest = 6;

struct Hit {
    double time = 0.0; // in seconds
    double weight = 0.0;
};

// The loud ones are heavier.
std::vector<Hit> hits_of(std::span<const Transient> transients, std::uint32_t sample_rate)
{
    std::vector<Hit> hits;
    for (const Transient& each : transients) {
        hits.push_back({.time = static_cast<double>(each.frame) / sample_rate,
                        .weight = std::pow(10.0, static_cast<double>(each.strength_db) / 40.0)});
    }
    return hits;
}

// How much of the hits goes round with a frequency, 0 to 1.
double agreement(std::span<const Hit> hits, double hertz)
{
    std::complex<double> sum = 0.0;
    double all = 0.0;
    for (const Hit& hit : hits) {
        sum += std::polar(hit.weight, 2.0 * std::numbers::pi * hertz * hit.time);
        all += hit.weight;
    }
    return all > 0.0 ? std::abs(sum) / all : 0.0;
}

// The tempo that most of the file has, roughly: from windows, so that one that wanders is
// found too.
double rough_bpm(std::span<const Hit> hits, double from, double to)
{
    constexpr double window = 12.0;
    constexpr double ratio = 1.004;
    std::vector<double> tempos;
    for (double bpm = from; bpm <= to; bpm *= ratio) {
        tempos.push_back(bpm);
    }
    std::vector<double> scores(tempos.size());
    const double end = hits.back().time;
    for (double start = hits.front().time; start < end; start += window / 2.0) {
        const auto first = std::ranges::lower_bound(hits, start, {}, &Hit::time);
        const auto last = std::ranges::lower_bound(hits, start + window, {}, &Hit::time);
        const std::span<const Hit> here(first, last);
        if (here.size() < fewest && here.size() != hits.size()) {
            continue;
        }
        for (std::size_t n = 0; n < tempos.size(); ++n) {
            const double hertz = tempos[n] / 60.0;
            // Beats, and what divides them.
            scores[n] += agreement(here, hertz) + agreement(here, 2.0 * hertz)
                         + 0.5 * agreement(here, 4.0 * hertz);
        }
    }
    // Of tempos that go as well, the more usual one.
    for (std::size_t n = 0; n < tempos.size(); ++n) {
        const double octaves = std::log2(tempos[n] / usual) / 0.6;
        scores[n] *= std::exp(-0.5 * octaves * octaves);
    }
    return tempos[static_cast<std::size_t>(std::ranges::max_element(scores) - scores.begin())];
}

// The beats around `bpm` that go best through the hits: at every time the best way to it, from
// a beat a little more or less than one before. `stiff`: how much a step that is not even costs.
std::vector<double> track(std::span<const Hit> hits, double length, double bpm, double stiff)
{
    const auto count = static_cast<std::size_t>(length / step) + 2;
    std::vector<float> loud(count);
    for (const Hit& hit : hits) {
        // Wide enough for a hand that is not a machine.
        constexpr double spread = 0.010;
        const auto near = static_cast<std::ptrdiff_t>(std::llround(hit.time / step));
        for (std::ptrdiff_t at = near - 8; at <= near + 8; ++at) {
            if (at >= 0 && at < static_cast<std::ptrdiff_t>(count)) {
                const double off = (static_cast<double>(at) * step - hit.time) / spread;
                auto& here = loud[static_cast<std::size_t>(at)];
                here = std::max(here, static_cast<float>(hit.weight * std::exp(-0.5 * off * off)));
            }
        }
    }
    const double period = 60.0 / bpm / step;
    const auto least = static_cast<std::size_t>(std::floor(period * 0.8));
    const auto most = static_cast<std::size_t>(std::ceil(period * 1.25));
    std::vector<float> costs;
    for (std::size_t back = least; back <= most; ++back) {
        const double off = std::log(static_cast<double>(back) / period);
        costs.push_back(static_cast<float>(stiff * off * off));
    }
    std::vector<float> best(count);
    std::vector<std::uint32_t> before(count); // how far back; 0: it is the first
    for (std::size_t at = 0; at < count; ++at) {
        float most_before = 0.0F;
        for (std::size_t back = least; back <= most && back <= at; ++back) {
            const float score = best[at - back] - costs[back - least];
            if (score > most_before) {
                most_before = score;
                before[at] = static_cast<std::uint32_t>(back);
            }
        }
        best[at] = most_before + loud[at];
    }
    std::size_t at = static_cast<std::size_t>(std::ranges::max_element(best) - best.begin());
    std::vector<double> beats{static_cast<double>(at) * step};
    while (before[at] != 0) {
        at -= before[at];
        beats.push_back(static_cast<double>(at) * step);
    }
    std::ranges::reverse(beats);
    return beats;
}

// The hit that a beat is at, if there is one: the heaviest within reach, nearer ones first.
const Hit* hit_at(std::span<const Hit> hits, double beat)
{
    const Hit* found = nullptr;
    double most = 0.0;
    for (auto hit = std::ranges::lower_bound(hits, beat - reach, {}, &Hit::time);
         hit != hits.end() && hit->time <= beat + reach; ++hit) {
        const double off = (hit->time - beat) / reach;
        if (const double score = hit->weight * (1.0 - 0.7 * off * off); score > most) {
            most = score;
            found = &*hit;
        }
    }
    return found;
}

// A straight line through points, the way that costs least.
struct Line {
    double at_zero = 0.0;
    double each = 0.0;
};
struct Point {
    double beat = 0.0;
    double time = 0.0;
    double weight = 1.0;
};
Line line_through(std::span<const Point> points)
{
    double weight = 0.0;
    double beats = 0.0;
    double times = 0.0;
    for (const Point& point : points) {
        weight += point.weight;
        beats += point.weight * point.beat;
        times += point.weight * point.time;
    }
    beats /= weight;
    times /= weight;
    double both = 0.0;
    double square = 0.0;
    for (const Point& point : points) {
        both += point.weight * (point.beat - beats) * (point.time - times);
        square += point.weight * (point.beat - beats) * (point.beat - beats);
    }
    const double each = square > 0.0 ? both / square : 0.0;
    return {.at_zero = times - each * beats, .each = each};
}

} // namespace

std::optional<FoundTempo> find_tempo(std::span<const Transient> transients, std::size_t frames,
                                     std::uint32_t sample_rate)
{
    const std::vector<Hit> hits = hits_of(transients, sample_rate);
    if (hits.size() < fewest) {
        return std::nullopt;
    }
    const double length = static_cast<double>(frames) / sample_rate;
    const double rough = rough_bpm(hits, slowest, fastest);
    const std::vector<double> beats = track(hits, length, rough, 300.0);
    if (beats.size() < 4) {
        return std::nullopt;
    }
    // The line through the beats that are told; then without those far from it, and again.
    std::vector<Point> points;
    for (std::size_t n = 0; n < beats.size(); ++n) {
        if (const Hit* const hit = hit_at(hits, beats[n])) {
            points.push_back(
                {.beat = static_cast<double>(n), .time = hit->time, .weight = hit->weight});
        }
    }
    if (points.size() < 4) {
        return std::nullopt;
    }
    Line line = line_through(points);
    // Where the tracker took a beat too many or too few, all after it is beside the line. So
    // the beats are counted anew, by the line, from the middle of the file outwards.
    for (const double far : {0.25, 0.12, 0.06, 0.06}) {
        std::vector<Point> near;
        for (const Hit& hit : hits) {
            const double beat = (hit.time - line.at_zero) / line.each;
            const double whole = std::round(beat);
            if (std::abs(beat - whole) <= far) {
                near.push_back({.beat = whole, .time = hit.time, .weight = hit.weight});
            }
        }
        if (near.size() >= 4) {
            line = line_through(near);
        }
    }
    if (!(line.each > 0.0)) {
        return std::nullopt;
    }

    // Is it steady? Each part of the file has to have its hits on the line's sixteenths.
    constexpr int parts = 8;
    int agree = 0;
    int asked = 0;
    for (int part = 0; part < parts; ++part) {
        const double from = length * part / parts;
        const double to = length * (part + 1) / parts;
        double on = 0.0;
        double all = 0.0;
        std::size_t number = 0;
        for (const Hit& hit : hits) {
            if (hit.time < from || hit.time >= to) {
                continue;
            }
            const double beat = (hit.time - line.at_zero) / line.each;
            // Eighths: sixteenths may be swung.
            const double off = std::abs(beat * 2.0 - std::round(beat * 2.0)) / 2.0 * line.each;
            on += off <= 0.02 ? hit.weight : 0.0;
            all += hit.weight;
            ++number;
        }
        if (number >= 3) {
            ++asked;
            agree += on >= 0.6 * all ? 1 : 0;
        }
    }
    FoundTempo found{.bpm = 60.0 / line.each,
                     .first_beat = 0.0,
                     .sure = asked >= 3 && agree * 4 >= asked * 3};
    // The first beat that a hit tells well.
    const double heaviest = std::ranges::max(hits, {}, &Hit::weight).weight;
    double first = line.at_zero;
    for (const Hit& hit : hits) {
        const double beat = std::round((hit.time - line.at_zero) / line.each);
        const double at = line.at_zero + beat * line.each;
        if (std::abs(hit.time - at) <= reach && hit.weight >= 0.3 * heaviest) {
            first = at;
            break;
        }
    }
    while (first < -reach) {
        first += line.each;
    }
    found.first_beat = std::max(first, 0.0) * sample_rate;
    return found;
}

std::vector<Beat> follow_beats(std::span<const Transient> transients, std::size_t frames,
                               std::uint32_t sample_rate, double bpm)
{
    const std::vector<Hit> hits = hits_of(transients, sample_rate);
    if (hits.size() < fewest) {
        return {};
    }
    const double length = static_cast<double>(frames) / sample_rate;
    const double rough = rough_bpm(hits, bpm * 0.85, bpm * 1.18);
    const std::vector<double> tracked = track(hits, length, rough, 100.0);
    std::vector<Beat> beats;
    for (const double beat : tracked) {
        const Hit* const hit = hit_at(hits, beat);
        beats.push_back({.frame = (hit != nullptr ? hit->time : beat) * sample_rate,
                         .told = hit != nullptr});
    }
    while (!beats.empty() && !beats.back().told) {
        beats.pop_back();
    }
    const auto first = std::ranges::find_if(beats, &Beat::told);
    beats.erase(beats.begin(), first);
    // Those between two that are told are evenly between them.
    for (std::size_t n = 0; n < beats.size(); ++n) {
        if (beats[n].told) {
            continue;
        }
        std::size_t next = n;
        while (!beats[next].told) {
            ++next;
        }
        const double each = (beats[next].frame - beats[n - 1].frame)
                            / static_cast<double>(next - n + 1);
        for (; n < next; ++n) {
            beats[n].frame = beats[n - 1].frame + each;
        }
    }
    return beats;
}

bool fits_beats(std::span<const Transient> transients, std::size_t frames,
                std::uint32_t sample_rate, double beats)
{
    const std::vector<Hit> hits = hits_of(transients, sample_rate);
    if (hits.size() < 4 || !(beats > 0.0) || frames == 0) {
        return false;
    }
    const double sixteenth = static_cast<double>(frames) / sample_rate / beats / 4.0;
    const double near = std::min(0.02, 0.2 * sixteenth);
    double on = 0.0;
    double all = 0.0;
    for (const Hit& hit : hits) {
        const double at = hit.time / sixteenth;
        const double nearest = std::round(at);
        const double late = (at - nearest) * sixteenth;
        // Every second one may be swung: up to a third of a sixteenth late. One nearer to the
        // next than to its own is still counted so.
        const bool even = std::fmod(nearest, 2.0) == 0.0;
        const bool fits = std::abs(late) <= near
                          || (!even && late > 0.0 && late <= sixteenth / 3.0 + near);
        on += fits ? hit.weight : 0.0;
        all += hit.weight;
    }
    return on >= 0.9 * all;
}

} // namespace evenflow::engine
