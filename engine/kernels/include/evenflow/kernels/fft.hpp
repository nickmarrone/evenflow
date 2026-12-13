// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <memory>
#include <vector>

namespace evenflow::kernels {

// Fourier transforms whose sizes are powers of two, with the real and imaginary
// parts in arrays of their own. Rubber Band is built to use RealFft in place of
// its own transform (see cmake/ThirdParty.cmake) and spends most of its time
// there, so they are written for the compiler to vectorise.
//
// Construction allocates and may take a lock; the transforms do neither and are
// real-time safe (RT-1). One object is for one thread at a time. Objects of one
// size share their tables.
//
// `Real` is float or double.

// The transform of `size` complex numbers.
template <typename Real>
class SplitFft {
public:
    // `size` is a power of two, at least 2; throws std::invalid_argument if not.
    explicit SplitFft(std::size_t size);

    [[nodiscard]] std::size_t size() const noexcept { return size_; }

    // out[k] = sum over n of in[n] * exp(-2 pi i k n / size), unscaled. No two
    // arrays may overlap. For the inverse, also unscaled, swap the real and the
    // imaginary arrays in both the input and the output.
    void transform(const Real* in_real, const Real* in_imag, Real* out_real,
                   Real* out_imag) noexcept;

private:
    std::size_t size_;
    std::shared_ptr<const std::vector<Real>> twiddles_;
    std::vector<Real> work_real_;
    std::vector<Real> work_imag_;
};

// The transform of `size` real numbers into the first size / 2 + 1 bins, which
// are all there is to know about them, and back.
template <typename Real>
class RealFft {
public:
    // `size` is a power of two, at least 4; throws std::invalid_argument if not.
    explicit RealFft(std::size_t size);

    [[nodiscard]] std::size_t size() const noexcept { return 2 * half_.size(); }
    [[nodiscard]] std::size_t bins() const noexcept { return half_.size() + 1; }

    // `in` holds size() numbers, the outputs bins() each. Unscaled.
    void forward(const Real* in, Real* out_real, Real* out_imag) noexcept;

    // The reverse: `out` becomes size() times what forward() was given.
    void inverse(const Real* in_real, const Real* in_imag, Real* out) noexcept;

private:
    SplitFft<Real> half_;
    std::shared_ptr<const std::vector<Real>> twiddles_;
    std::vector<Real> a_real_;
    std::vector<Real> a_imag_;
    std::vector<Real> b_real_;
    std::vector<Real> b_imag_;
};

extern template class SplitFft<float>;
extern template class SplitFft<double>;
extern template class RealFft<float>;
extern template class RealFft<double>;

} // namespace evenflow::kernels
