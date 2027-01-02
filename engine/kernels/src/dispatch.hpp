// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Compiles a function twice for x86-64: for any processor, and for those with
// AVX2 and FMA, which work on twice as many numbers at a time. Elsewhere, and
// with MSVC, there is one version.

#if (defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)
#define EVENFLOW_KERNEL_AVX2 1
#else
#define EVENFLOW_KERNEL_AVX2 0
#endif

// Both versions need the work inlined into them.
#if defined(__GNUC__) || defined(__clang__)
#define EVENFLOW_KERNEL_INLINE inline __attribute__((always_inline))
#define EVENFLOW_KERNEL_RESTRICT __restrict__
#elif defined(_MSC_VER)
#define EVENFLOW_KERNEL_INLINE __forceinline
#define EVENFLOW_KERNEL_RESTRICT __restrict
#else
#define EVENFLOW_KERNEL_INLINE inline
#define EVENFLOW_KERNEL_RESTRICT
#endif

// Before a loop whose rounds do not touch what another round writes. Without it a compiler has
// to allow for that where it cannot see how far apart two places are, and leaves the loop as it is.
#if defined(__clang__)
#define EVENFLOW_KERNEL_INDEPENDENT _Pragma("clang loop vectorize(assume_safety)")
#elif defined(__GNUC__)
#define EVENFLOW_KERNEL_INDEPENDENT _Pragma("GCC ivdep")
#elif defined(_MSC_VER)
#define EVENFLOW_KERNEL_INDEPENDENT __pragma(loop(ivdep))
#else
#define EVENFLOW_KERNEL_INDEPENDENT
#endif

// Defines `name`, which calls the always-inlined `work` in the version for this
// processor.
#if EVENFLOW_KERNEL_AVX2

namespace evenflow::kernels {
inline const bool has_avx2 = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
}

#define EVENFLOW_KERNEL_DISPATCH(name, work)                                                       \
    template <typename... Arguments>                                                               \
    __attribute__((target("avx2,fma"))) void name##_avx2(Arguments... arguments) noexcept          \
    {                                                                                              \
        work(arguments...);                                                                        \
    }                                                                                              \
    template <typename... Arguments>                                                               \
    void name(Arguments... arguments) noexcept                                                     \
    {                                                                                              \
        if (evenflow::kernels::has_avx2) {                                                         \
            name##_avx2(arguments...);                                                             \
        } else {                                                                                   \
            work(arguments...);                                                                    \
        }                                                                                          \
    }

#else

#define EVENFLOW_KERNEL_DISPATCH(name, work)                                                       \
    template <typename... Arguments>                                                               \
    void name(Arguments... arguments) noexcept                                                     \
    {                                                                                              \
        work(arguments...);                                                                        \
    }

#endif
