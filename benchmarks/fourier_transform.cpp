// SPDX-License-Identifier: AGPL-3.0-or-later

// PERF-1, for what most of the time of stretched tracks goes into: a Fourier transform of 2048
// numbers takes at most 3.5 us. Compiled to work out one number at a time it takes 5, compiled
// for several 2: nothing else says so when a compiler no longer sees that it may.

#include "benchmark.hpp"

#include <evenflow/kernels/fft.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace evenflow::benchmark {

Result fourier_transform(const Options& options, JobProgress& progress)
{
    constexpr double target_us = 3.5;
    constexpr int at_once = 100;
    kernels::RealFft<float> fft(2048);
    std::vector<float> in(fft.size());
    for (std::size_t n = 0; n < in.size(); ++n) {
        in[n] = static_cast<float>(std::sin(0.1 * static_cast<double>(n * n % 977)));
    }
    std::vector<float> real(fft.bins());
    std::vector<float> imag(fft.bins());
    std::vector<double> took(options.brief ? 3 : 20'000);
    float seen = 0.0F;
    for (std::size_t round = 0; round < took.size(); ++round) {
        const auto begin = std::chrono::steady_clock::now();
        for (int n = 0; n < at_once; ++n) {
            fft.forward(in.data(), real.data(), imag.data());
            in[0] = 0.5F - in[0]; // or it could be worked out once
            seen += real[1];
        }
        const std::chrono::duration<double, std::micro> time =
            std::chrono::steady_clock::now() - begin;
        took[round] = time.count() / at_once;
        progress.update(static_cast<double>(round + 1) / static_cast<double>(took.size()));
    }
    if (!std::isfinite(seen)) {
        throw std::runtime_error("the transform gave no numbers");
    }
    const auto middle = took.begin() + static_cast<std::ptrdiff_t>(took.size() / 2);
    std::ranges::nth_element(took, middle);
    std::ostringstream text;
    text << std::fixed << std::setprecision(1) << "a transform of " << fft.size() << " numbers takes "
         << *middle << " us (target: at most " << target_us << ")";
    return {.passed = *middle <= target_us, .measured = text.str()};
}

} // namespace evenflow::benchmark
