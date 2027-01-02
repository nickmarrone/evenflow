# Rubber Band is built from a changed copy, with our own inner loops

Rubber Band's finer engine, as released, is too slow for PERF-1. With its built-in Fourier transform, 64 stretched stereo Tracks need about one and a half times the time that the development machine's 16 hardware threads have. Nearly all of it goes into a few loops over the bins of a spectrum: the Fourier transform, the conversion to and from polar form, two median filters, the search for peaks and the advance of phases. They work in double precision and the compiler vectorises few of them.

So we build a copy of its sources with changes of our own:

- those loops call our own vectorised ones in `engine/kernels/`, which are compiled for any processor and, on x86-64 with GCC or Clang, also for AVX2, chosen at run time. Whether a compiler does vectorise a loop has to be measured: GCC and Clang left that of the Fourier transform as it was for as long as they could not see that its rounds are independent. The benchmark `fourier-transform` tells;
- its numbers are `float` instead of `double`, which halves the memory that a stretcher works through. With dozens of stretchers at once, memory is the limit and not arithmetic;
- resetting a stretcher does not allocate (RT-1).

The submodule stays exactly as released. CMake makes the copy in the build tree: whole files of ours are in `cmake/rubberband/`, small replacements in `cmake/ThirdParty.cmake`. Configuring fails if an original is not the one a change was made for, so an update of Rubber Band cannot silently lose a change. Files made from Rubber Band's stay under its licence.

The algorithm is unchanged, but the output is not the released library's sample for sample: at a ratio of 1 the two agree to -120 dB, while at others a rounding difference grows in the phases of noisy bins. Measured on a chord with drums at ratios from 0.8 to 1.5, our copy is as far from the released library (about -10 dB as a waveform, -25 to -30 dB as spectra) as Rubber Band's own single-precision build is, with levels within 0.03 dB. So the tests check pitch, length and level, not samples.

## Rejected

- **Accelerate's vDSP on Apple**, which Rubber Band's single-file build takes there. It is fast, but on a busy Apple M1 two renders of the same clip differed in their last bits nine times in ten, and never with our loops (720 runs of each). With our loops everywhere, a render depends on our code alone, and every platform runs the same.
- **FFTW.** A large dependency with its own build system, and the transform is only part of the time.
- **SLEEF** for the transform and the polar conversion. Another large dependency for a few hundred lines, and Rubber Band's medians and phases would still be slow.
- **Intel IPP.** Not free software.
- **Rubber Band's faster engine.** Its authors rate it below the finer one, and the high-quality mode exists for how it sounds (ADR 0009).
- **A fork of Rubber Band as the submodule.** A second repository to keep up to date, for a handful of changes that are easier to review here.
- **`-ffast-math`.** It gained almost nothing once memory was the limit, and it lets the compiler drop checks for values that are not numbers.
