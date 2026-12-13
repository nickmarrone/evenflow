// SPDX-License-Identifier: GPL-2.0-or-later

// Evenflow's Fourier transform as an implementation for Rubber Band's FFT class.
// The copy of Rubber Band that we build uses it in place of D_Builtin, and
// includes this file inside the namespace RubberBand::FFTs of src/common/FFT.cpp
// (see cmake/ThirdParty.cmake).

class D_Kernels : public FFTImpl
{
public:
    D_Kernels(int size) :
        m_size(size), m_bins(size / 2 + 1),
        m_float(new Work<float>(size)), m_double(new Work<double>(size)) { }

    int getSize() const { return m_size; }
    FFT::Precisions getSupportedPrecisions() const {
        return FFT::SinglePrecision | FFT::DoublePrecision;
    }

    void initFloat() { }
    void initDouble() { }

#define EVENFLOW_FFT_IMPL(T, W)                                                           \
    void forward(const T *in, T *re, T *im) { W->fft.forward(in, re, im); }               \
    void forwardInterleaved(const T *in, T *out) {                                        \
        W->fft.forward(in, W->re(), W->im());                                             \
        const T *const parts[2] = { W->re(), W->im() };                                   \
        v_interleave(out, parts, 2, m_bins);                                              \
    }                                                                                     \
    void forwardPolar(const T *in, T *mag, T *phase) {                                    \
        W->fft.forward(in, W->re(), W->im());                                             \
        v_cartesian_to_polar(mag, phase, W->re(), W->im(), m_bins);                       \
    }                                                                                     \
    void forwardMagnitude(const T *in, T *mag) {                                          \
        W->fft.forward(in, W->re(), W->im());                                             \
        v_cartesian_to_magnitudes(mag, W->re(), W->im(), m_bins);                         \
    }                                                                                     \
    void inverse(const T *re, const T *im, T *out) { W->fft.inverse(re, im, out); }       \
    void inverseInterleaved(const T *in, T *out) {                                        \
        T *const parts[2] = { W->re(), W->im() };                                         \
        v_deinterleave(parts, in, 2, m_bins);                                             \
        W->fft.inverse(W->re(), W->im(), out);                                            \
    }                                                                                     \
    void inversePolar(const T *mag, const T *phase, T *out) {                             \
        v_polar_to_cartesian(W->re(), W->im(), mag, phase, m_bins);                       \
        W->fft.inverse(W->re(), W->im(), out);                                            \
    }                                                                                     \
    void inverseCepstral(const T *mag, T *cep) {                                          \
        for (int i = 0; i < m_bins; ++i) {                                                \
            W->re()[i] = T(log(mag[i] + T(0.000001)));                                    \
            W->im()[i] = T(0);                                                            \
        }                                                                                 \
        W->fft.inverse(W->re(), W->im(), cep);                                            \
    }

    EVENFLOW_FFT_IMPL(float, m_float)
    EVENFLOW_FFT_IMPL(double, m_double)
#undef EVENFLOW_FFT_IMPL

private:
    template <typename T> struct Work {
        explicit Work(int size) : fft(size), real(size / 2 + 1), imag(size / 2 + 1) { }
        T *re() { return real.data(); }
        T *im() { return imag.data(); }
        evenflow::kernels::RealFft<T> fft;
        std::vector<T> real;
        std::vector<T> imag;
    };
    const int m_size;
    const int m_bins;
    std::unique_ptr<Work<float>> m_float;
    std::unique_ptr<Work<double>> m_double;
};
