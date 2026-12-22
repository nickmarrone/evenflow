// SPDX-License-Identifier: AGPL-3.0-or-later

#include "parametric_eq_effect.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/parametric_eq_curve.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <utility>

namespace evenflow::engine {

namespace {

constexpr double fade_seconds = 0.01;
constexpr double default_q = 0.71;

// The analogue prototypes, as squared magnitudes in y = (f / f0)^2.
enum class Kind : std::uint8_t { bell, low_shelf, high_shelf, low_cut, high_cut, notch };

struct Biquad {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
};

struct SectionCoef {
    double a1 = 0.0;
    double a2 = 0.0;
    double a3 = 0.0;
    double k = 0.0;
    double m_hi = 0.0;
    double m_bp = 0.0;
    double m_lo = 1.0;
};

struct State {
    double ic1 = 0.0;
    double ic2 = 0.0;
};

// Map the analogue frequency y to the digital variable phi = sin^2(w/2) by
// y = k phi / (1 - c phi). The matched filters of Vicanek are used with this
// first-order warp, chosen so the magnitude matches the analog prototype close
// to Nyquist (PEQ-6).
struct Warp {
    double k = 1.0;
    double c = 0.0;
};

void analog_nd(Kind kind, double q, double gain_db, double* n, double* d) noexcept
    EVENFLOW_REALTIME
{
    const double a = std::pow(10.0, gain_db / 40.0);
    const double sq = std::sqrt(a);
    const double q2 = (sq / q) * (sq / q);
    switch (kind) {
    case Kind::bell:
        n[0] = 1.0;
        n[1] = -2.0 + (a / q) * (a / q);
        n[2] = 1.0;
        d[0] = 1.0;
        d[1] = -2.0 + (1.0 / (a * q)) * (1.0 / (a * q));
        d[2] = 1.0;
        break;
    case Kind::low_shelf:
        n[0] = a * a * a * a;
        n[1] = a * a * (-2.0 * a + q2);
        n[2] = a * a;
        d[0] = 1.0;
        d[1] = -2.0 * a + q2;
        d[2] = a * a;
        break;
    case Kind::high_shelf:
        n[0] = a * a;
        n[1] = a * a * (-2.0 * a + q2);
        n[2] = a * a * a * a;
        d[0] = a * a;
        d[1] = -2.0 * a + q2;
        d[2] = 1.0;
        break;
    case Kind::low_cut:
        n[0] = 0.0;
        n[1] = 0.0;
        n[2] = 1.0;
        d[0] = 1.0;
        d[1] = -2.0 + 1.0 / (q * q);
        d[2] = 1.0;
        break;
    case Kind::high_cut:
        n[0] = 1.0;
        n[1] = 0.0;
        n[2] = 0.0;
        d[0] = 1.0;
        d[1] = -2.0 + 1.0 / (q * q);
        d[2] = 1.0;
        break;
    case Kind::notch:
        n[0] = 1.0;
        n[1] = -2.0;
        n[2] = 1.0;
        d[0] = 1.0;
        d[1] = -2.0 + 1.0 / (q * q);
        d[2] = 1.0;
        break;
    }
}

// Substitute y = k phi / (1 - c phi) into a quadratic in y. The result is a
// quadratic in phi: c0 + c1 phi + c2 phi^2.
void substitute(const double* a, const Warp& warp, double* out) noexcept EVENFLOW_REALTIME
{
    const double k = warp.k;
    const double c = warp.c;
    out[0] = a[0];
    out[1] = -2.0 * c * a[0] + a[1] * k;
    out[2] = c * c * a[0] - a[1] * k * c + a[2] * k * k;
}

[[nodiscard]] bool basis_to_biquad(double b0, double b1, double b2, double a0, double a1,
                                   double a2, Biquad& out) noexcept EVENFLOW_REALTIME
{
    if (!(a0 > 0.0 && a1 > 0.0 && b1 > 0.0 && b0 >= 0.0) || !std::isfinite(a0)
        || !std::isfinite(a1) || !std::isfinite(b1)) {
        return false;
    }
    const double sa = std::sqrt(a0);
    const double sb = std::sqrt(a1);
    const double sum = sa + sb;
    double scale = 0.0;
    if (std::abs(a2) < 1e-15) {
        scale = 2.0 / sum;
    } else {
        const double disc = sum * sum + 4.0 * a2;
        if (!(disc >= 0.0)) {
            return false;
        }
        const double root = std::sqrt(disc);
        scale = (-sum + root) / a2;
        if (!(scale > 0.0)) {
            scale = (-sum - root) / a2;
        }
    }
    if (!(scale > 0.0) || !std::isfinite(scale)) {
        return false;
    }
    const double p = scale * sa;
    const double q = scale * sb;
    const double da1 = 0.5 * (p - q);
    const double da2 = 0.5 * (p + q) - 1.0;
    if (!(std::abs(da2) < 1.0 && 1.0 + da2 > std::abs(da1) + 1e-12)) {
        return false;
    }
    const double bp0 = scale * scale * b0;
    const double bp1 = scale * scale * b1;
    const double bp2 = scale * scale * b2;
    const double s0 = std::sqrt(std::max(bp0, 0.0));
    const double s1 = std::sqrt(bp1);
    const double w = 0.5 * (s0 + s1);
    const double disc = w * w + bp2;
    if (!(w > 0.0) || !(disc >= -1e-12)) {
        return false;
    }
    const double b0_out = 0.5 * (w + std::sqrt(std::max(0.0, disc)));
    if (!(b0_out > 0.0)) {
        return false;
    }
    const double b1_out = 0.5 * (s0 - s1);
    const double b2_out = -bp2 / (4.0 * b0_out);
    out = {.b0 = b0_out, .b1 = b1_out, .b2 = b2_out, .a1 = da1, .a2 = da2};
    return std::isfinite(out.b0) && std::isfinite(out.b1) && std::isfinite(out.b2)
           && std::isfinite(out.a1) && std::isfinite(out.a2);
}

[[nodiscard]] bool to_section(const Biquad& q, SectionCoef& out) noexcept EVENFLOW_REALTIME
{
    const double p = 1.0 + q.a1 + q.a2;
    const double r = 1.0 - q.a1 + q.a2;
    if (!(p > 0.0 && r > 0.0)) {
        return false;
    }
    const double g = std::sqrt(p / r);
    const double k = 2.0 * (1.0 - q.a2) / (g * r);
    if (!(g > 0.0 && k > 0.0) || !std::isfinite(g) || !std::isfinite(k)) {
        return false;
    }
    const double d0 = 1.0 + g * k + g * g;
    const double a1 = 1.0 / (1.0 + g * (g + k));
    out.k = k;
    out.a1 = a1;
    out.a2 = g * a1;
    out.a3 = g * g * a1;
    out.m_hi = d0 * (q.b0 - q.b1 + q.b2) / 4.0;
    out.m_bp = d0 * (q.b0 - q.b2) / (2.0 * g);
    out.m_lo = d0 * (q.b0 + q.b1 + q.b2) / (4.0 * g * g);
    return std::isfinite(out.m_hi) && std::isfinite(out.m_bp) && std::isfinite(out.m_lo);
}

[[nodiscard]] SectionCoef identity_section() noexcept
{
    SectionCoef out;
    out.k = 2.0;
    out.a1 = 1.0 / (1.0 + 1.0 * 3.0);
    out.a2 = out.a1;
    out.a3 = out.a2;
    out.m_hi = 1.0;
    out.m_bp = 2.0;
    out.m_lo = 1.0;
    return out;
}

[[nodiscard]] Biquad design_biquad(Kind kind, double q, double gain_db,
                                   const Warp& warp) noexcept EVENFLOW_REALTIME
{
    double n[3];
    double d[3];
    double nb[3];
    double db[3];
    analog_nd(kind, q, gain_db, n, d);
    substitute(n, warp, nb);
    substitute(d, warp, db);
    // Convert from the polynomial basis (1, phi, phi^2) to the basis used by
    // the magnitude-squared biquad formula: (1 - phi), phi, 4 phi (1 - phi).
    const double b0 = nb[0];
    const double b1 = nb[0] + nb[1] + nb[2];
    const double b2 = -nb[2] / 4.0;
    const double a0 = db[0];
    const double a1 = db[0] + db[1] + db[2];
    const double a2 = -db[2] / 4.0;
    Biquad out;
    if (basis_to_biquad(b0, b1, b2, a0, a1, a2, out)) {
        return out;
    }
    // Should not happen for a value in the table's ranges; keep the sound.
    return {};
}

// The warp that puts the analogue curve in its place at two frequencies, and near
// it from there down to 0 Hz (PEQ-6). One is the band's own, or for a shelf the
// lower edge of its slope; the other is where the curve would go furthest wrong
// by 16 kHz. Both were chosen by measuring every kind at 48 kHz.
[[nodiscard]] Warp warp_for(double f0, double rate, Kind kind,
                            double gain_db) noexcept EVENFLOW_REALTIME
{
    double first = f0;
    double second = f0;
    switch (kind) {
    case Kind::bell:
    case Kind::notch:
        second = 13000.0;
        break;
    case Kind::low_shelf:
    case Kind::high_shelf: {
        const double apart = std::pow(10.0, std::abs(gain_db) / 80.0);
        first = f0 / apart;
        second = std::min(f0 * apart, 16000.0);
        break;
    }
    case Kind::low_cut:
        second = std::min(0.7 * f0, 8500.0);
        break;
    case Kind::high_cut:
        second = 14500.0;
        break;
    }
    const double half_turn = std::numbers::pi / rate;
    const double highest = 0.475 * std::numbers::pi;
    const double x0 = std::min(half_turn * first, highest);
    double x1 = std::min(half_turn * second, highest);
    if (std::abs(x1 - x0) < 1e-3 * x0) {
        x1 = 0.998 * x0; // one frequency: near enough its slope there
    }
    const double phi0 = std::sin(x0) * std::sin(x0);
    const double phi1 = std::sin(x1) * std::sin(x1);
    const double ratio0 = x0 * x0 / phi0;
    const double ratio1 = x1 * x1 / phi1;
    const double c = (ratio1 - ratio0) / (ratio1 * phi1 - ratio0 * phi0);
    const double own = half_turn * f0;
    return {.k = ratio0 * (1.0 - c * phi0) / (own * own), .c = c};
}

[[nodiscard]] double butterworth_q(int order, int section) noexcept EVENFLOW_REALTIME
{
    // Q of the Butterworth section k (0 based, from the lowest Q up).
    const double angle = std::numbers::pi * static_cast<double>(order - 1 - 2 * section)
                         / static_cast<double>(2 * order);
    return 1.0 / (2.0 * std::sin(angle));
}

[[nodiscard]] double svf_step(const SectionCoef& c, State& s, double in) noexcept EVENFLOW_REALTIME
{
    const double v3 = in - s.ic2;
    const double v1 = c.a1 * s.ic1 + c.a2 * v3;
    const double v2 = s.ic2 + c.a2 * s.ic1 + c.a3 * v3;
    s.ic1 = 2.0 * v1 - s.ic1;
    s.ic2 = 2.0 * v2 - s.ic2;
    const double high = in - c.k * v1 - v2;
    return c.m_hi * high + c.m_bp * v1 + c.m_lo * v2;
}

} // namespace

struct ParametricEqData {
    struct Voice {
        bool working = false;
        int type = 0;
        int sides = 0;
        int sections = 0;
        std::array<SectionCoef, 4> coef{};
        // What `coef` was worked out for.
        bool built = false;
        double frequency = 0.0;
        double q = 0.0;
        double gain_db = 0.0;
        std::array<std::array<State, 4>, 2> state{};

        void reset() noexcept EVENFLOW_REALTIME
        {
            for (auto& channel : state) {
                for (State& s : channel) {
                    s = {};
                }
            }
        }
    };

    struct Band {
        bool initialized = false;
        int front = 0;
        int back = 0;
        bool fading = false;
        std::size_t fade_left = 0;
        double blend = 1.0;
        std::array<Voice, 2> voices{};

        [[nodiscard]] bool busy() const noexcept EVENFLOW_REALTIME
        {
            return fading || voices[static_cast<std::size_t>(front)].working;
        }
    };

    // Listen (PEQ-8): the band asked for, the one heard (kept while it fades
    // out), and how far the sound has gone from the EQ's over to that band's part.
    struct Listening {
        static constexpr std::size_t chunk = 256;
        int wanted = -1;
        int band = -1;
        double blend = 0.0;
        std::array<State, 2> state{};
        // What went in, for the band's part to be taken from after the EQ ran.
        std::array<double, chunk> left{};
        std::array<double, chunk> right{};

        [[nodiscard]] bool idle() const noexcept EVENFLOW_REALTIME
        {
            return wanted < 0 && band < 0;
        }
    };

    double rate = 48000.0;
    std::size_t fade_frames = 1;
    std::array<Band, 8> bands{};
    Listening listening{};
};

namespace {

using Data = ParametricEqData;

[[nodiscard]] int type_from(double value) noexcept EVENFLOW_REALTIME
{
    const int type = static_cast<int>(std::lround(std::clamp(value, 0.0, 9.0)));
    return std::clamp(type, 0, 9);
}

[[nodiscard]] int sides_from(double value) noexcept EVENFLOW_REALTIME
{
    const int sides = static_cast<int>(std::lround(std::clamp(value, 0.0, 4.0)));
    return std::clamp(sides, 0, 4);
}

[[nodiscard]] bool is_bell_or_shelf(int type) noexcept EVENFLOW_REALTIME
{
    return type >= 0 && type <= 2;
}

[[nodiscard]] bool same_structure(const Data::Voice& v, bool working, int type, int sides) noexcept
    EVENFLOW_REALTIME
{
    if (v.working != working) {
        return false;
    }
    return !working || (v.type == type && v.sides == sides);
}

void configure_voice(Data::Voice& v, bool working, int type, int sides) noexcept EVENFLOW_REALTIME
{
    v = Data::Voice{};
    v.working = working;
    v.type = type;
    v.sides = sides;
}

void update_structure(Data& d, Data::Band& b, bool working, int type, int sides) noexcept
    EVENFLOW_REALTIME
{
    if (!b.initialized) {
        configure_voice(b.voices[0], working, type, sides);
        b.front = 0;
        b.back = 0;
        b.blend = 1.0;
        b.fading = false;
        b.fade_left = 0;
        b.initialized = true;
        return;
    }
    const Data::Voice& active = b.voices[static_cast<std::size_t>(b.front)];
    if (same_structure(active, working, type, sides)) {
        return;
    }
    if (b.fading) {
        b.fading = false;
        b.fade_left = 0;
        b.blend = 1.0;
        configure_voice(b.voices[static_cast<std::size_t>(b.back)], false, active.type,
                        active.sides);
    }
    const int old_front = b.front;
    const int next = 1 - old_front;
    configure_voice(b.voices[static_cast<std::size_t>(next)], working, type, sides);
    b.front = next;
    b.back = old_front;
    b.blend = 0.0;
    b.fade_left = d.fade_frames;
    b.fading = true;
}

void advance_fade(Data& d, Data::Band& b) noexcept EVENFLOW_REALTIME
{
    if (!b.fading) {
        return;
    }
    if (b.fade_left <= 1) {
        b.fade_left = 0;
        b.fading = false;
        b.blend = 1.0;
        Data::Voice& old = b.voices[static_cast<std::size_t>(b.back)];
        old.reset();
        old.working = false;
        return;
    }
    --b.fade_left;
    b.blend = 1.0 - static_cast<double>(b.fade_left) / static_cast<double>(d.fade_frames);
}

void advance_fade_by(Data& d, Data::Band& b, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (!b.fading) {
        return;
    }
    if (frames >= b.fade_left) {
        b.fade_left = 0;
        b.fading = false;
        b.blend = 1.0;
        Data::Voice& old = b.voices[static_cast<std::size_t>(b.back)];
        old.reset();
        old.working = false;
        return;
    }
    b.fade_left -= frames;
    b.blend = 1.0 - static_cast<double>(b.fade_left) / static_cast<double>(d.fade_frames);
}

[[nodiscard]] double channel_step(Data::Voice& v, int channel, double x) noexcept EVENFLOW_REALTIME
{
    for (int i = 0; i < v.sections; ++i) {
        x = svf_step(v.coef[static_cast<std::size_t>(i)],
                     v.state[static_cast<std::size_t>(channel)][static_cast<std::size_t>(i)], x);
    }
    return x;
}

[[nodiscard]] std::pair<double, double> apply_voice(Data::Voice& v, double in_l,
                                                    double in_r) noexcept EVENFLOW_REALTIME
{
    if (!v.working) {
        return {in_l, in_r};
    }
    switch (static_cast<ParametricEqSides::Value>(v.sides)) {
    case ParametricEqSides::both:
        return {channel_step(v, 0, in_l), channel_step(v, 1, in_r)};
    case ParametricEqSides::left:
        return {channel_step(v, 0, in_l), in_r};
    case ParametricEqSides::right:
        return {in_l, channel_step(v, 1, in_r)};
    case ParametricEqSides::mid: {
        const double mid = 0.5 * (in_l + in_r);
        const double side = 0.5 * (in_l - in_r);
        const double filtered = channel_step(v, 0, mid);
        return {filtered + side, filtered - side};
    }
    case ParametricEqSides::side: {
        const double mid = 0.5 * (in_l + in_r);
        const double side = 0.5 * (in_l - in_r);
        const double filtered = channel_step(v, 0, side);
        return {mid + filtered, mid - filtered};
    }
    }
    return {in_l, in_r};
}

// Runs a voice's sections over a block, one after the other, on `Count` channels at once.
template <std::size_t Count>
void run_sections(Data::Voice& v, const std::array<double*, Count>& channels,
                  const std::array<std::size_t, Count>& states, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    for (std::size_t i = 0; i < static_cast<std::size_t>(v.sections); ++i) {
        // Copies, which the compiler knows that no sample is written into.
        const SectionCoef coef = v.coef[i];
        std::array<State, Count> state;
        for (std::size_t c = 0; c < Count; ++c) {
            state[c] = v.state[states[c]][i];
        }
        for (std::size_t n = 0; n < frames; ++n) {
            for (std::size_t c = 0; c < Count; ++c) {
                channels[c][n] = svf_step(coef, state[c], channels[c][n]);
            }
        }
        for (std::size_t c = 0; c < Count; ++c) {
            v.state[states[c]][i] = state[c];
        }
    }
}

// apply_voice() over a block, in place.
void run_voice(Data::Voice& v, double* left, double* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    switch (static_cast<ParametricEqSides::Value>(v.sides)) {
    case ParametricEqSides::both: run_sections<2>(v, {left, right}, {0, 1}, frames); return;
    case ParametricEqSides::left: run_sections<1>(v, {left}, {0}, frames); return;
    case ParametricEqSides::right: run_sections<1>(v, {right}, {1}, frames); return;
    case ParametricEqSides::mid:
    case ParametricEqSides::side: break;
    }
    for (std::size_t n = 0; n < frames; ++n) {
        const auto [out_l, out_r] = apply_voice(v, left[n], right[n]);
        left[n] = out_l;
        right[n] = out_r;
    }
}

// The sections a band is made of, from the lowest Q up, as the analogue curves
// each follows: shared by the filters and the panel's curve (PEQ-7).
struct SectionPlan {
    Kind kind = Kind::bell;
    double q = default_q;
    double gain_db = 0.0;
};
struct BandPlan {
    double f0 = 1000.0;
    std::array<SectionPlan, 4> sections{};
    int count = 0;
};

[[nodiscard]] BandPlan plan_band(int type, double f0, double q, double gain_db,
                                 double rate) noexcept EVENFLOW_REALTIME
{
    BandPlan plan;
    plan.f0 = std::clamp(f0, 20.0, std::min(20000.0, rate * 0.49));
    const double clamp_q = std::clamp(q, 0.1, 18.0);
    const double clamp_gain = std::clamp(gain_db, -18.0, 18.0);
    const auto add = [&](Kind kind, double section_q, double section_gain) noexcept {
        if (plan.count < 4) {
            plan.sections[static_cast<std::size_t>(plan.count++)] = {
                .kind = kind, .q = section_q, .gain_db = section_gain};
        }
    };
    const auto cut_add = [&](Kind kind, int order) noexcept {
        const int sections = order / 2;
        const double last_base = butterworth_q(order, sections - 1);
        const double scale = clamp_q / default_q;
        for (int i = 0; i < sections; ++i) {
            double section_q = butterworth_q(order, i);
            if (i == sections - 1) {
                section_q = last_base * scale;
            }
            add(kind, section_q, 0.0);
        }
    };
    switch (type) {
    case 0:
        add(Kind::bell, clamp_q, clamp_gain);
        break;
    case 1:
        add(Kind::low_shelf, clamp_q, clamp_gain);
        break;
    case 2:
        add(Kind::high_shelf, clamp_q, clamp_gain);
        break;
    case 3:
        add(Kind::low_cut, clamp_q * std::numbers::sqrt2 / 2.0 / default_q, 0.0);
        break;
    case 4:
        cut_add(Kind::low_cut, 4);
        break;
    case 5:
        cut_add(Kind::low_cut, 8);
        break;
    case 6:
        add(Kind::high_cut, clamp_q * std::numbers::sqrt2 / 2.0 / default_q, 0.0);
        break;
    case 7:
        cut_add(Kind::high_cut, 4);
        break;
    case 8:
        cut_add(Kind::high_cut, 8);
        break;
    case 9:
        add(Kind::notch, clamp_q, 0.0);
        break;
    default:
        break;
    }
    return plan;
}

void build_voice(Data::Voice& v, double f0, double q, double gain_db, double rate) noexcept
    EVENFLOW_REALTIME
{
    if (v.built && v.frequency == f0 && v.q == q && v.gain_db == gain_db) {
        return;
    }
    v.built = true;
    v.frequency = f0;
    v.q = q;
    v.gain_db = gain_db;
    const BandPlan plan = plan_band(v.type, f0, q, gain_db, rate);
    v.sections = plan.count;
    for (int i = 0; i < plan.count; ++i) {
        const SectionPlan& section = plan.sections[static_cast<std::size_t>(i)];
        const Warp warp = warp_for(plan.f0, rate, section.kind, section.gain_db);
        const Biquad bq = design_biquad(section.kind, section.q, section.gain_db, warp);
        SectionCoef coef;
        if (!to_section(bq, coef)) {
            coef = identity_section();
        }
        v.coef[static_cast<std::size_t>(i)] = coef;
    }
}

[[nodiscard]] bool works_at(bool on, int type, bool gain_steady_zero) noexcept EVENFLOW_REALTIME
{
    return on && !(is_bell_or_shelf(type) && gain_steady_zero);
}

[[nodiscard]] int type_of(const BuiltInEffect::Settings& settings, std::size_t band,
                          std::size_t frame) noexcept EVENFLOW_REALTIME
{
    return type_from(
        settings[ParametricEqSetting::band(band, ParametricEqSetting::type)].at(frame));
}

[[nodiscard]] int sides_of(const BuiltInEffect::Settings& settings, std::size_t band,
                           std::size_t frame) noexcept EVENFLOW_REALTIME
{
    return sides_from(
        settings[ParametricEqSetting::band(band, ParametricEqSetting::sides)].at(frame));
}

[[nodiscard]] bool on_of(const BuiltInEffect::Settings& settings, std::size_t band,
                         std::size_t frame) noexcept EVENFLOW_REALTIME
{
    return settings[ParametricEqSetting::band(band, ParametricEqSetting::on)].at(frame) >= 0.5;
}

[[nodiscard]] double gain_of(const BuiltInEffect::Settings& settings, std::size_t band,
                             std::size_t frame) noexcept EVENFLOW_REALTIME
{
    return settings[ParametricEqSetting::band(band, ParametricEqSetting::gain)].at(frame);
}

[[nodiscard]] constexpr std::size_t setting_index(std::size_t band, ParametricEqSetting::Field f)
    noexcept EVENFLOW_REALTIME
{
    return ParametricEqSetting::band(band, f);
}

} // namespace

ParametricEqEffect::ParametricEqEffect(double sample_rate)
    : data_(std::make_unique<ParametricEqData>())
{
    data_->rate = sample_rate > 0.0 ? sample_rate : 48000.0;
    data_->fade_frames = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::lround(data_->rate * fade_seconds)));
}

ParametricEqEffect::~ParametricEqEffect() = default;

namespace {

// The bands and Output over the next `frames` frames, in place.
void equalize(Data& data, BuiltInEffect::Settings settings, double* left, double* right,
              std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const DestinationBlock& output = settings[ParametricEqSetting::output];

    // FX-3: with no band doing anything and Output steady at 0 dB, the output is
    // the input bit for bit, and no sample is touched.
    bool all_neutral = output.steady && output.value == 0.0;
    if (all_neutral) {
        for (std::size_t band = 0; band < 8 && all_neutral; ++band) {
            if (data.bands[band].busy()) {
                all_neutral = false;
                break;
            }
            const DestinationBlock& on = settings[setting_index(band, ParametricEqSetting::on)];
            if (!on.steady) {
                all_neutral = false;
                break;
            }
            if (on.value < 0.5) {
                continue;
            }
            const DestinationBlock& type_block =
                settings[setting_index(band, ParametricEqSetting::type)];
            if (!type_block.steady) {
                all_neutral = false;
                break;
            }
            const int type = type_from(type_block.value);
            if (!is_bell_or_shelf(type)) {
                all_neutral = false;
                break;
            }
            const DestinationBlock& gain =
                settings[setting_index(band, ParametricEqSetting::gain)];
            if (!(gain.steady && gain.value == 0.0)) {
                all_neutral = false;
                break;
            }
        }
    }
    if (all_neutral) {
        // The bands have still been seen in their neutral state, so switching
        // one on later fades rather than starting at once.
        for (std::size_t band = 0; band < 8; ++band) {
            if (!data.bands[band].initialized) {
                update_structure(data, data.bands[band], false, 0, 0);
            }
        }
        return;
    }

    for (std::size_t band = 0; band < 8; ++band) {
        Data::Band& b = data.bands[band];
        bool steady = true;
        for (std::size_t field = 0; field < 6; ++field) {
            if (!settings[ParametricEqSetting::band(band, static_cast<ParametricEqSetting::Field>(
                                                                  field))]
                     .steady) {
                steady = false;
                break;
            }
        }
        const bool gain_steady_zero =
            settings[setting_index(band, ParametricEqSetting::gain)].steady
            && settings[setting_index(band, ParametricEqSetting::gain)].value == 0.0;
        if (steady) {
            const bool on = on_of(settings, band, 0);
            const int type = type_of(settings, band, 0);
            const int sides = sides_of(settings, band, 0);
            const bool working = works_at(on, type, gain_steady_zero);
            update_structure(data, b, working, type, sides);
            if (!b.busy()) {
                continue;
            }
            const double freq = settings[setting_index(band, ParametricEqSetting::frequency)].value;
            const double q = settings[setting_index(band, ParametricEqSetting::q)].value;
            const double gain = settings[setting_index(band, ParametricEqSetting::gain)].value;
            Data::Voice& front = b.voices[static_cast<std::size_t>(b.front)];
            Data::Voice& back = b.voices[static_cast<std::size_t>(b.back)];
            if (!b.fading) {
                if (!front.working) {
                    continue;
                }
                build_voice(front, freq, q, gain, data.rate);
                run_voice(front, left, right, frames);
                continue;
            }
            if (front.working) {
                build_voice(front, freq, q, gain, data.rate);
            }
            if (back.working) {
                build_voice(back, freq, q, gain, data.rate);
            }
            for (std::size_t n = 0; n < frames; ++n) {
                const double in_l = left[n];
                const double in_r = right[n];
                const auto [old_l, old_r] = apply_voice(back, in_l, in_r);
                const auto [new_l, new_r] = apply_voice(front, in_l, in_r);
                left[n] = old_l + b.blend * (new_l - old_l);
                right[n] = old_r + b.blend * (new_r - old_r);
                advance_fade(data, b);
            }
            continue;
        }
        // Settings move within the block: read each frame.
        for (std::size_t n = 0; n < frames; ++n) {
            const bool on = on_of(settings, band, n);
            const int type = type_of(settings, band, n);
            const int sides = sides_of(settings, band, n);
            const bool working = works_at(on, type, gain_steady_zero);
            update_structure(data, b, working, type, sides);
            if (!b.busy()) {
                continue;
            }
            const double freq = settings[setting_index(band, ParametricEqSetting::frequency)].at(n);
            const double q = settings[setting_index(band, ParametricEqSetting::q)].at(n);
            const double gain = gain_of(settings, band, n);
            Data::Voice& f = b.voices[static_cast<std::size_t>(b.front)];
            Data::Voice& g = b.voices[static_cast<std::size_t>(b.back)];
            const double in_l = left[n];
            const double in_r = right[n];
            if (!b.fading) {
                if (!f.working) {
                    continue;
                }
                build_voice(f, freq, q, gain, data.rate);
                const auto [out_l, out_r] = apply_voice(f, in_l, in_r);
                left[n] = out_l;
                right[n] = out_r;
                continue;
            }
            if (f.working) {
                build_voice(f, freq, q, gain, data.rate);
            }
            if (g.working) {
                build_voice(g, freq, q, gain, data.rate);
            }
            const auto [old_l, old_r] = apply_voice(g, in_l, in_r);
            const auto [new_l, new_r] = apply_voice(f, in_l, in_r);
            left[n] = old_l + b.blend * (new_l - old_l);
            right[n] = old_r + b.blend * (new_r - old_r);
            advance_fade(data, b);
        }
    }

    if (output.steady) {
        if (output.value != 0.0) {
            const double gain = std::pow(10.0, output.value / 20.0);
            for (std::size_t n = 0; n < frames; ++n) {
                left[n] *= gain;
                right[n] *= gain;
            }
        }
    } else {
        for (std::size_t n = 0; n < frames; ++n) {
            const double gain = std::pow(10.0, output.at(n) / 20.0);
            left[n] *= gain;
            right[n] *= gain;
        }
    }
}

// The filter that takes the part of the sound a band works on: around a bell's or
// a notch's frequency, with its Q; below a low shelf or a low cut, which work on
// the lows; above a high shelf or a high cut. Each passes its part at the level it
// came in.
struct ListenFilter {
    SectionCoef coef;
    int sides = 0;
};

[[nodiscard]] ListenFilter listen_filter(BuiltInEffect::Settings settings, std::size_t band,
                                         double rate) noexcept EVENFLOW_REALTIME
{
    const auto type = static_cast<std::size_t>(type_of(settings, band, 0));
    const double f0 = std::clamp(settings[setting_index(band, ParametricEqSetting::frequency)].at(0),
                                 20.0, std::min(20000.0, rate * 0.49));
    const bool around = type == ParametricEqTypes::bell || type == ParametricEqTypes::notch;
    const double q =
        around ? std::clamp(settings[setting_index(band, ParametricEqSetting::q)].at(0), 0.1, 18.0)
               : default_q;
    const double g = std::tan(std::numbers::pi * f0 / rate);
    const double k = 1.0 / q;
    ListenFilter filter;
    filter.sides = sides_of(settings, band, 0);
    SectionCoef& c = filter.coef;
    c.k = k;
    c.a1 = 1.0 / (1.0 + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.m_hi = 0.0;
    c.m_bp = 0.0;
    c.m_lo = 0.0;
    const bool lows = type == ParametricEqTypes::low_shelf || type == ParametricEqTypes::low_cut_12
                      || type == ParametricEqTypes::low_cut_24
                      || type == ParametricEqTypes::low_cut_48;
    if (around) {
        c.m_bp = k;
    } else if (lows) {
        c.m_lo = 1.0;
    } else {
        c.m_hi = 1.0;
    }
    return filter;
}

[[nodiscard]] std::pair<double, double> listened(const ListenFilter& filter,
                                                 Data::Listening& l, double in_l,
                                                 double in_r) noexcept EVENFLOW_REALTIME
{
    switch (static_cast<ParametricEqSides::Value>(filter.sides)) {
    case ParametricEqSides::both:
        return {svf_step(filter.coef, l.state[0], in_l), svf_step(filter.coef, l.state[1], in_r)};
    case ParametricEqSides::left:
        return {svf_step(filter.coef, l.state[0], in_l), 0.0};
    case ParametricEqSides::right:
        return {0.0, svf_step(filter.coef, l.state[1], in_r)};
    case ParametricEqSides::mid: {
        const double mid = svf_step(filter.coef, l.state[0], 0.5 * (in_l + in_r));
        return {mid, mid};
    }
    case ParametricEqSides::side: {
        const double side = svf_step(filter.coef, l.state[0], 0.5 * (in_l - in_r));
        return {side, -side};
    }
    }
    return {0.0, 0.0};
}

} // namespace

void ParametricEqEffect::process(Settings settings, const ModulationTime& /*time*/, double* left,
                                 double* right, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    Data& data = *data_;
    Data::Listening& l = data.listening;
    if (l.idle() || settings.size() != ParametricEqSetting::count) {
        equalize(data, settings, left, right, frames);
        return;
    }
    const double step = 1.0 / static_cast<double>(data.fade_frames);
    std::array<DestinationBlock, ParametricEqSetting::count> part{};
    for (std::size_t start = 0; start < frames; start += Data::Listening::chunk) {
        const std::size_t count = std::min(Data::Listening::chunk, frames - start);
        for (std::size_t s = 0; s < part.size(); ++s) {
            part[s] = settings[s];
            if (!part[s].steady) {
                part[s].values += start;
            }
        }
        std::copy_n(left + start, count, l.left.begin());
        std::copy_n(right + start, count, l.right.begin());
        equalize(data, part, left + start, right + start, count);
        ListenFilter filter{};
        if (l.band >= 0) {
            filter = listen_filter(part, static_cast<std::size_t>(l.band), data.rate);
        }
        for (std::size_t n = 0; n < count; ++n) {
            if (l.band != l.wanted) {
                // Back to the EQ first, then over to the band asked for.
                l.blend = std::max(0.0, l.blend - step);
                if (l.blend == 0.0) {
                    l.band = l.wanted;
                    l.state = {};
                    if (l.band >= 0) {
                        filter = listen_filter(part, static_cast<std::size_t>(l.band), data.rate);
                    }
                }
            } else if (l.band >= 0) {
                l.blend = std::min(1.0, l.blend + step);
            }
            if (l.band < 0) {
                continue;
            }
            const auto [part_l, part_r] = listened(filter, l, l.left[n], l.right[n]);
            double& out_l = left[start + n];
            double& out_r = right[start + n];
            out_l += l.blend * (part_l - out_l);
            out_r += l.blend * (part_r - out_r);
        }
    }
}

void ParametricEqEffect::skip(Settings settings, const ModulationTime& /*time*/,
                              std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (frames == 0) {
        return;
    }
    Data& data = *data_;
    // Over silence a fade is not heard: the band asked for is heard at once.
    Data::Listening& l = data.listening;
    l.band = l.wanted;
    l.blend = l.band >= 0 ? 1.0 : 0.0;
    l.state = {};
    for (std::size_t band = 0; band < 8; ++band) {
        Data::Band& b = data.bands[band];
        bool steady = true;
        for (std::size_t field = 0; field < 6; ++field) {
            if (!settings[setting_index(band, static_cast<ParametricEqSetting::Field>(field))]
                     .steady) {
                steady = false;
                break;
            }
        }
        const bool gain_steady_zero =
            settings[setting_index(band, ParametricEqSetting::gain)].steady
            && settings[setting_index(band, ParametricEqSetting::gain)].value == 0.0;
        if (steady) {
            const bool working =
                works_at(on_of(settings, band, 0), type_of(settings, band, 0), gain_steady_zero);
            update_structure(data, b, working, type_of(settings, band, 0),
                             sides_of(settings, band, 0));
            advance_fade_by(data, b, frames);
            for (Data::Voice& v : b.voices) {
                v.reset();
            }
            continue;
        }
        for (std::size_t n = 0; n < frames; ++n) {
            const bool on = on_of(settings, band, n);
            const int type = type_of(settings, band, n);
            const int sides = sides_of(settings, band, n);
            update_structure(data, b, works_at(on, type, gain_steady_zero), type, sides);
            advance_fade(data, b);
        }
        for (Data::Voice& v : b.voices) {
            v.reset();
        }
    }
}

bool ParametricEqEffect::rings() const noexcept EVENFLOW_REALTIME
{
    constexpr double silence = 1e-6;
    if (data_->listening.band >= 0) {
        for (const State& s : data_->listening.state) {
            if (std::abs(s.ic1) > silence || std::abs(s.ic2) > silence) {
                return true;
            }
        }
    }
    for (const Data::Band& band : data_->bands) {
        for (const Data::Voice& v : band.voices) {
            for (const auto& channel : v.state) {
                for (const State& s : channel) {
                    if (std::abs(s.ic1) > silence || std::abs(s.ic2) > silence) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

void ParametricEqEffect::reset() noexcept EVENFLOW_REALTIME
{
    for (Data::Band& band : data_->bands) {
        band = Data::Band{};
    }
    Data::Listening& l = data_->listening;
    l.band = l.wanted;
    l.blend = l.band >= 0 ? 1.0 : 0.0;
    l.state = {};
}

void ParametricEqEffect::listen(std::optional<std::size_t> part) noexcept EVENFLOW_REALTIME
{
    data_->listening.wanted =
        part && *part < ParametricEqSetting::band_count ? static_cast<int>(*part) : -1;
}

double parametric_eq_band_db(std::span<const double> settings, std::size_t band,
                             double hz) noexcept
{
    if (settings.size() != ParametricEqSetting::count || band >= ParametricEqSetting::band_count
        || settings[setting_index(band, ParametricEqSetting::on)] < 0.5 || !(hz > 0.0)) {
        return 0.0;
    }
    const BandPlan plan =
        plan_band(type_from(settings[setting_index(band, ParametricEqSetting::type)]),
                  settings[setting_index(band, ParametricEqSetting::frequency)],
                  settings[setting_index(band, ParametricEqSetting::q)],
                  settings[setting_index(band, ParametricEqSetting::gain)],
                  std::numeric_limits<double>::infinity());
    const double y = (hz / plan.f0) * (hz / plan.f0);
    double db = 0.0;
    for (int i = 0; i < plan.count; ++i) {
        const SectionPlan& section = plan.sections[static_cast<std::size_t>(i)];
        double n[3];
        double d[3];
        analog_nd(section.kind, section.q, section.gain_db, n, d);
        const double top = n[0] + y * (n[1] + y * n[2]);
        const double bottom = d[0] + y * (d[1] + y * d[2]);
        db += 10.0 * std::log10(std::max(top, 1e-30) / bottom);
    }
    return db;
}

double parametric_eq_db(std::span<const double> settings, double hz) noexcept
{
    if (settings.size() != ParametricEqSetting::count) {
        return 0.0;
    }
    double db = settings[ParametricEqSetting::output];
    for (std::size_t band = 0; band < ParametricEqSetting::band_count; ++band) {
        db += parametric_eq_band_db(settings, band, hz);
    }
    return db;
}

} // namespace evenflow::engine
