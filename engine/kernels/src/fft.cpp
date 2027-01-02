// SPDX-License-Identifier: AGPL-3.0-or-later

// Stockham's autosort algorithm in radix 4, with one radix-2 pass at the end
// when the size is not a power of four. Every pass reads one pair of arrays and
// writes the other, which leaves the output in order without a bit reversal.

#include "dispatch.hpp"

#include <evenflow/kernels/fft.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace evenflow::kernels {

namespace {

template <typename Real>
struct Split {
    const Real* real;
    const Real* imag;
};

template <typename Real>
struct SplitOut {
    Real* real;
    Real* imag;
};

template <typename Real>
struct Twiddle {
    Real real;
    Real imag;
};

// The arrays of one SplitFft::transform().
template <typename Real>
struct Arrays {
    const Real* in_real;
    const Real* in_imag;
    Real* out_real;
    Real* out_imag;
    Real* work_real;
    Real* work_imag;
    // exp(-2 pi i m p / size) for p below size / 4: the real parts for m = 1,
    // then the imaginary ones, then both for m = 2 and for m = 3.
    const Real* twiddles;
};

// One butterfly: number `from` and the three `quarter` apart after it go to number `to` and the
// three `apart` after that.
template <typename Real>
EVENFLOW_KERNEL_INLINE void butterfly(const Real* EVENFLOW_KERNEL_RESTRICT xr,
                                      const Real* EVENFLOW_KERNEL_RESTRICT xi,
                                      Real* EVENFLOW_KERNEL_RESTRICT yr,
                                      Real* EVENFLOW_KERNEL_RESTRICT yi, std::size_t from,
                                      std::size_t quarter, std::size_t to, std::size_t apart,
                                      Twiddle<Real> w1, Twiddle<Real> w2,
                                      Twiddle<Real> w3) noexcept
{
    const Real ar = xr[from];
    const Real ai = xi[from];
    const Real br = xr[from + quarter];
    const Real bi = xi[from + quarter];
    const Real cr = xr[from + 2 * quarter];
    const Real ci = xi[from + 2 * quarter];
    const Real dr = xr[from + 3 * quarter];
    const Real di = xi[from + 3 * quarter];
    const Real sum_r = ar + cr;
    const Real sum_i = ai + ci;
    const Real dif_r = ar - cr;
    const Real dif_i = ai - ci;
    const Real other_sum_r = br + dr;
    const Real other_sum_i = bi + di;
    const Real other_dif_r = br - dr;
    const Real other_dif_i = bi - di;
    yr[to] = sum_r + other_sum_r;
    yi[to] = sum_i + other_sum_i;
    const Real y1r = dif_r + other_dif_i;
    const Real y1i = dif_i - other_dif_r;
    yr[to + apart] = y1r * w1.real - y1i * w1.imag;
    yi[to + apart] = y1r * w1.imag + y1i * w1.real;
    const Real y2r = sum_r - other_sum_r;
    const Real y2i = sum_i - other_sum_i;
    yr[to + 2 * apart] = y2r * w2.real - y2i * w2.imag;
    yi[to + 2 * apart] = y2r * w2.imag + y2i * w2.real;
    const Real y3r = dif_r - other_dif_i;
    const Real y3i = dif_i + other_dif_r;
    yr[to + 3 * apart] = y3r * w3.real - y3i * w3.imag;
    yi[to + 3 * apart] = y3r * w3.imag + y3i * w3.real;
}

// `count` butterflies side by side from `from` on, into arrays of their own first: then nothing
// that is written can be something that is still to be read, and compilers see that they may
// work out several at a time. `turned(m, n)` is the twiddle of output m + 1 of butterfly n.
template <std::size_t count, typename Real, typename Turned, typename Put>
EVENFLOW_KERNEL_INLINE void butterflies(Split<Real> in, std::size_t from, std::size_t quarter,
                                        Turned turned, Put put) noexcept
{
    Real made_r[4 * count];
    Real made_i[4 * count];
    EVENFLOW_KERNEL_INDEPENDENT
    for (std::size_t n = 0; n < count; ++n) {
        butterfly(in.real, in.imag, made_r, made_i, from + n, quarter, n, count, turned(0, n),
                  turned(1, n), turned(2, n));
    }
    put(static_cast<const Real*>(made_r), static_cast<const Real*>(made_i));
}

// One radix-4 pass over `size` numbers: transforms of `length` each, `stride`
// of them side by side.
template <typename Real>
EVENFLOW_KERNEL_INLINE void radix4_pass(std::size_t size, std::size_t length, std::size_t stride,
                                        Split<Real> in, SplitOut<Real> out,
                                        const Real* twiddles) noexcept
{
    constexpr std::size_t block = 8;
    const std::size_t quarter = size / 4;
    const Real* const w = twiddles;
    const auto turned_at = [w, quarter](std::size_t m, std::size_t t) noexcept {
        return Twiddle<Real>{.real = w[t + 2 * m * quarter], .imag = w[t + (2 * m + 1) * quarter]};
    };
    if (stride == 1) { // each has twiddles of its own, and its four outputs side by side
        std::size_t p = 0;
        for (; p + block <= quarter; p += block) {
            butterflies<block>(
                in, p, quarter,
                [&](std::size_t m, std::size_t n) noexcept { return turned_at(m, p + n); },
                [&](const Real* made_r, const Real* made_i) noexcept {
                    const auto in_order = [](const Real* made, Real* to) noexcept {
                        for (std::size_t n = 0; n < block; ++n) {
                            to[4 * n] = made[n];
                            to[4 * n + 1] = made[n + block];
                            to[4 * n + 2] = made[n + 2 * block];
                            to[4 * n + 3] = made[n + 3 * block];
                        }
                    };
                    in_order(made_r, out.real + 4 * p);
                    in_order(made_i, out.imag + 4 * p);
                });
        }
        for (; p < quarter; ++p) {
            butterfly(in.real, in.imag, out.real, out.imag, p, quarter, 4 * p, std::size_t{1},
                      turned_at(0, p), turned_at(1, p), turned_at(2, p));
        }
        return;
    }
    const auto side_by_side = [&]<std::size_t count>(std::integral_constant<std::size_t, count>)
                                  noexcept {
        for (std::size_t p = 0; p < length / 4; ++p) {
            const std::size_t t = p * stride;
            const Twiddle<Real> w1 = turned_at(0, t);
            const Twiddle<Real> w2 = turned_at(1, t);
            const Twiddle<Real> w3 = turned_at(2, t);
            for (std::size_t q = 0; q < stride; q += count) {
                butterflies<count>(
                    in, t + q, quarter,
                    [&](std::size_t m, std::size_t) noexcept {
                        return m == 0 ? w1 : m == 1 ? w2 : w3;
                    },
                    [&](const Real* made_r, const Real* made_i) noexcept {
                        for (std::size_t m = 0; m < 4; ++m) {
                            const std::size_t to = 4 * t + q + m * stride;
                            std::copy_n(made_r + m * count, count, out.real + to);
                            std::copy_n(made_i + m * count, count, out.imag + to);
                        }
                    });
            }
        }
    };
    // A stride is a power of four.
    if (stride == 4) {
        side_by_side(std::integral_constant<std::size_t, 4>{});
    } else {
        side_by_side(std::integral_constant<std::size_t, block>{});
    }
}

template <typename Real>
EVENFLOW_KERNEL_INLINE void radix2_pass(std::size_t size, Split<Real> in,
                                        SplitOut<Real> out) noexcept
{
    const std::size_t half = size / 2;
    const Real* EVENFLOW_KERNEL_RESTRICT const xr = in.real;
    const Real* EVENFLOW_KERNEL_RESTRICT const xi = in.imag;
    Real* EVENFLOW_KERNEL_RESTRICT const yr = out.real;
    Real* EVENFLOW_KERNEL_RESTRICT const yi = out.imag;
    EVENFLOW_KERNEL_INDEPENDENT
    for (std::size_t q = 0; q < half; ++q) {
        yr[q] = xr[q] + xr[q + half];
        yi[q] = xi[q] + xi[q + half];
        yr[q + half] = xr[q] - xr[q + half];
        yi[q + half] = xi[q] - xi[q + half];
    }
}

template <typename Real>
EVENFLOW_KERNEL_INLINE void run_passes(std::size_t size, const Arrays<Real>& arrays) noexcept
{
    const auto bits = static_cast<unsigned>(std::countr_zero(size));
    const unsigned passes = (bits + 1) / 2;
    const SplitOut<Real> out{.real = arrays.out_real, .imag = arrays.out_imag};
    const SplitOut<Real> work{.real = arrays.work_real, .imag = arrays.work_imag};
    // The last pass writes `out`, the one before it `work`, and so on.
    SplitOut<Real> to = passes % 2 == 1 ? out : work;
    SplitOut<Real> next = passes % 2 == 1 ? work : out;
    Split<Real> from{.real = arrays.in_real, .imag = arrays.in_imag};
    std::size_t stride = 1;
    for (std::size_t length = size; length > 1; length /= 4) {
        if (length == 2) {
            radix2_pass(size, from, to);
            break;
        }
        // The first two strides are constants, so that the compiler sees how
        // short the inner loop is.
        if (stride == 1) {
            radix4_pass(size, length, 1, from, to, arrays.twiddles);
        } else if (stride == 4) {
            radix4_pass(size, length, 4, from, to, arrays.twiddles);
        } else {
            radix4_pass(size, length, stride, from, to, arrays.twiddles);
        }
        from = Split<Real>{.real = to.real, .imag = to.imag};
        std::swap(to, next);
        stride *= 4;
    }
}

// Between the transform of size / 2 complex numbers, made of the even and the odd
// real ones, and that of all of them. `w` holds exp(-2 pi i k / size), the real
// parts first, for k up to size / 4.
template <typename Real>
EVENFLOW_KERNEL_INLINE void split_halves(std::size_t half, const Real* EVENFLOW_KERNEL_RESTRICT xr,
                                         const Real* EVENFLOW_KERNEL_RESTRICT xi,
                                         Real* EVENFLOW_KERNEL_RESTRICT yr,
                                         Real* EVENFLOW_KERNEL_RESTRICT yi,
                                         const Real* EVENFLOW_KERNEL_RESTRICT w) noexcept
{
    const std::size_t quarter = half / 2;
    const Real* EVENFLOW_KERNEL_RESTRICT const wr = w;
    const Real* EVENFLOW_KERNEL_RESTRICT const wi = w + quarter + 1;
    yr[0] = xr[0] + xi[0];
    yi[0] = 0;
    yr[half] = xr[0] - xi[0];
    yi[half] = 0;
    constexpr Real scale = Real(0.5);
    EVENFLOW_KERNEL_INDEPENDENT
    for (std::size_t k = 1; k < quarter; ++k) {
        const Real even_r = xr[k] + xr[half - k];
        const Real even_i = xi[k] - xi[half - k];
        const Real odd_r = xi[k] + xi[half - k];
        const Real odd_i = xr[half - k] - xr[k];
        const Real turned_r = odd_r * wr[k] - odd_i * wi[k];
        const Real turned_i = odd_r * wi[k] + odd_i * wr[k];
        yr[k] = scale * (even_r + turned_r);
        yi[k] = scale * (even_i + turned_i);
        yr[half - k] = scale * (even_r - turned_r);
        yi[half - k] = scale * (turned_i - even_i);
    }
    yr[quarter] = xr[quarter];
    yi[quarter] = -xi[quarter];
}

template <typename Real>
EVENFLOW_KERNEL_INLINE void join_halves(std::size_t half, const Real* EVENFLOW_KERNEL_RESTRICT xr,
                                        const Real* EVENFLOW_KERNEL_RESTRICT xi,
                                        Real* EVENFLOW_KERNEL_RESTRICT yr,
                                        Real* EVENFLOW_KERNEL_RESTRICT yi,
                                        const Real* EVENFLOW_KERNEL_RESTRICT w) noexcept
{
    const std::size_t quarter = half / 2;
    const Real* EVENFLOW_KERNEL_RESTRICT const wr = w;
    const Real* EVENFLOW_KERNEL_RESTRICT const wi = w + quarter + 1;
    yr[0] = xr[0] + xr[half];
    yi[0] = xr[0] - xr[half];
    EVENFLOW_KERNEL_INDEPENDENT
    for (std::size_t k = 1; k < quarter; ++k) {
        const Real even_r = xr[k] + xr[half - k];
        const Real even_i = xi[k] - xi[half - k];
        const Real turned_r = xr[k] - xr[half - k];
        const Real turned_i = xi[k] + xi[half - k];
        const Real odd_r = turned_r * wr[k] + turned_i * wi[k];
        const Real odd_i = turned_i * wr[k] - turned_r * wi[k];
        yr[k] = even_r - odd_i;
        yi[k] = even_i + odd_r;
        yr[half - k] = even_r + odd_i;
        yi[half - k] = odd_r - even_i;
    }
    yr[quarter] = 2 * xr[quarter];
    yi[quarter] = -2 * xi[quarter];
}

template <typename Real>
EVENFLOW_KERNEL_INLINE void deinterleave(std::size_t half, const Real* EVENFLOW_KERNEL_RESTRICT in,
                                         Real* EVENFLOW_KERNEL_RESTRICT even,
                                         Real* EVENFLOW_KERNEL_RESTRICT odd) noexcept
{
    for (std::size_t i = 0; i < half; ++i) {
        even[i] = in[2 * i];
        odd[i] = in[2 * i + 1];
    }
}

template <typename Real>
EVENFLOW_KERNEL_INLINE void interleave(std::size_t half, const Real* EVENFLOW_KERNEL_RESTRICT even,
                                       const Real* EVENFLOW_KERNEL_RESTRICT odd,
                                       Real* EVENFLOW_KERNEL_RESTRICT out) noexcept
{
    for (std::size_t i = 0; i < half; ++i) {
        out[2 * i] = even[i];
        out[2 * i + 1] = odd[i];
    }
}

EVENFLOW_KERNEL_DISPATCH(dispatch_passes, run_passes)
EVENFLOW_KERNEL_DISPATCH(dispatch_split, split_halves)
EVENFLOW_KERNEL_DISPATCH(dispatch_join, join_halves)
EVENFLOW_KERNEL_DISPATCH(dispatch_deinterleave, deinterleave)
EVENFLOW_KERNEL_DISPATCH(dispatch_interleave, interleave)

// Tables by size, kept for as long as a transform uses them.
template <typename Real>
class SharedTables {
public:
    using Table = std::shared_ptr<const std::vector<Real>>;

    template <typename Make>
    Table get(std::size_t size, Make make)
    {
        const std::lock_guard lock(mutex_);
        std::weak_ptr<const std::vector<Real>>& kept = tables_[size];
        Table table = kept.lock();
        if (!table) {
            table = std::make_shared<const std::vector<Real>>(make());
            kept = table;
        }
        return table;
    }

private:
    std::mutex mutex_;
    std::map<std::size_t, std::weak_ptr<const std::vector<Real>>> tables_;
};

template <typename Real>
std::shared_ptr<const std::vector<Real>> pass_twiddles(std::size_t size)
{
    static SharedTables<Real> tables;
    return tables.get(size, [size] {
        const std::size_t quarter = size / 4;
        std::vector<Real> table(6 * quarter);
        for (std::size_t m = 0; m < 3; ++m) {
            for (std::size_t p = 0; p < quarter; ++p) {
                const double angle = -2.0 * std::numbers::pi * static_cast<double>((m + 1) * p)
                                     / static_cast<double>(size);
                table[2 * m * quarter + p] = static_cast<Real>(std::cos(angle));
                table[(2 * m + 1) * quarter + p] = static_cast<Real>(std::sin(angle));
            }
        }
        return table;
    });
}

template <typename Real>
std::shared_ptr<const std::vector<Real>> half_twiddles(std::size_t size)
{
    static SharedTables<Real> tables;
    return tables.get(size, [size] {
        const std::size_t count = size / 4 + 1;
        std::vector<Real> table(2 * count);
        for (std::size_t k = 0; k < count; ++k) {
            const double angle =
                -2.0 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(size);
            table[k] = static_cast<Real>(std::cos(angle));
            table[count + k] = static_cast<Real>(std::sin(angle));
        }
        return table;
    });
}

std::size_t checked(std::size_t size, std::size_t least)
{
    if (size < least || !std::has_single_bit(size)) {
        throw std::invalid_argument("The size of a Fourier transform must be a power of two");
    }
    return size;
}

} // namespace

template <typename Real>
SplitFft<Real>::SplitFft(std::size_t size)
    : size_(checked(size, 2)), twiddles_(pass_twiddles<Real>(size)), work_real_(size),
      work_imag_(size)
{
}

template <typename Real>
void SplitFft<Real>::transform(const Real* in_real, const Real* in_imag, Real* out_real,
                               Real* out_imag) noexcept
{
    dispatch_passes(size_, Arrays<Real>{.in_real = in_real,
                                        .in_imag = in_imag,
                                        .out_real = out_real,
                                        .out_imag = out_imag,
                                        .work_real = work_real_.data(),
                                        .work_imag = work_imag_.data(),
                                        .twiddles = twiddles_->data()});
}

template <typename Real>
RealFft<Real>::RealFft(std::size_t size)
    : half_(checked(size, 4) / 2), twiddles_(half_twiddles<Real>(size)), a_real_(size / 2),
      a_imag_(size / 2), b_real_(size / 2), b_imag_(size / 2)
{
}

template <typename Real>
void RealFft<Real>::forward(const Real* in, Real* out_real, Real* out_imag) noexcept
{
    const std::size_t half = half_.size();
    dispatch_deinterleave(half, in, a_real_.data(), a_imag_.data());
    half_.transform(a_real_.data(), a_imag_.data(), b_real_.data(), b_imag_.data());
    dispatch_split(half, static_cast<const Real*>(b_real_.data()),
                   static_cast<const Real*>(b_imag_.data()), out_real, out_imag,
                   twiddles_->data());
}

template <typename Real>
void RealFft<Real>::inverse(const Real* in_real, const Real* in_imag, Real* out) noexcept
{
    const std::size_t half = half_.size();
    dispatch_join(half, in_real, in_imag, a_real_.data(), a_imag_.data(), twiddles_->data());
    half_.transform(a_imag_.data(), a_real_.data(), b_imag_.data(), b_real_.data());
    dispatch_interleave(half, static_cast<const Real*>(b_real_.data()),
                        static_cast<const Real*>(b_imag_.data()), out);
}

template class SplitFft<float>;
template class SplitFft<double>;
template class RealFft<float>;
template class RealFft<double>;

} // namespace evenflow::kernels
