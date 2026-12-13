/* -*- c-basic-offset: 4 indent-tabs-mode: nil -*-  vi:set ts=8 sts=4 sw=4: */

/*
    Rubber Band Library
    An audio time-stretching and pitch-shifting library.
    Copyright 2007-2024 Particular Programs Ltd.

    This program is free software; you can redistribute it and/or
    modify it under the terms of the GNU General Public License as
    published by the Free Software Foundation; either version 2 of the
    License, or (at your option) any later version.  See the file
    COPYING included with this distribution for more information.

    Alternatively, if you have a valid commercial licence for the
    Rubber Band Library obtained by agreement with the copyright
    holders, you may redistribute and/or modify it under the terms
    described in that licence.

    If you wish to distribute code using the Rubber Band Library
    under terms other than those of the GNU General Public License,
    you must obtain a valid commercial licence before doing so.
*/

// Modified for Evenflow, to take the place of Rubber Band's file in the copy that
// we build (see cmake/ThirdParty.cmake): advance() does the same with the
// vectorised kernels, over runs of bins that are treated alike.

#ifndef RUBBERBAND_PHASE_ADVANCE_H
#define RUBBERBAND_PHASE_ADVANCE_H

#include "Guide.h"

#include "../common/Log.h"
#include "../common/mathmisc.h"
#include "../common/Profiler.h"

#include <evenflow/kernels/peaks.hpp>
#include <evenflow/kernels/phase.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace RubberBand
{

class GuidedPhaseAdvance
{
public:
    struct Parameters {
        int fftSize;
        double sampleRate;
        int channels;
        bool singleWindowMode;
        Parameters(int _fftSize, double _sampleRate, int _channels,
                   bool _singleWindow) :
            fftSize(_fftSize), sampleRate(_sampleRate), channels(_channels),
            singleWindowMode(_singleWindow) { }
    };
    
    GuidedPhaseAdvance(Parameters parameters, Log log) :
        m_parameters(parameters),
        m_log(log),
        m_binCount(parameters.fftSize / 2 + 1),
        m_peakFinder(size_t(m_binCount)),
        m_channelLock(size_t(parameters.channels)),
        m_reported(false) {
        int ch = m_parameters.channels;
        m_currentPeaks = allocate_and_zero_channels<int>(ch, m_binCount);
        m_prevPeaks = allocate_and_zero_channels<int>(ch, m_binCount);
        m_greatestChannel = allocate_and_zero<int>(m_binCount);
        m_prevInPhase = allocate_and_zero_channels<process_t>(ch, m_binCount);
        m_prevOutPhase = allocate_and_zero_channels<process_t>(ch, m_binCount);
        m_unlocked = allocate_and_zero_channels<process_t>(ch, m_binCount);

        for (int c = 0; c < ch; ++c) {
            for (int i = 0; i < m_binCount; ++i) {
                m_prevPeaks[c][i] = i;
            }
        }
    }

    ~GuidedPhaseAdvance() {
        int ch = m_parameters.channels;
        deallocate_channels(m_currentPeaks, ch);
        deallocate_channels(m_prevPeaks, ch);
        deallocate(m_greatestChannel);
        deallocate_channels(m_prevInPhase, ch);
        deallocate_channels(m_prevOutPhase, ch);
        deallocate_channels(m_unlocked, ch);
    }

    void reset() {
        int ch = m_parameters.channels;
        v_zero_channels(m_prevPeaks, ch, m_binCount);
        v_zero_channels(m_prevInPhase, ch, m_binCount);
        v_zero_channels(m_prevOutPhase, ch, m_binCount);
    }
    
    void advance(process_t *const *outPhase,
                 const process_t *const *mag,
                 const process_t *const *phase,
                 const process_t *const *prevMag,
                 const Guide::Configuration &configuration,
                 const Guide::Guidance *const *guidance,
                 bool usingMidSide,
                 int inhop,
                 int outhop) {

        Profiler profiler("GuidedPhaseAdvance::advance");
        
        int myFftBand = 0;
        int bandi = 0;
        for (const auto &fband : guidance[0]->fftBands) {
            if (fband.fftSize == m_parameters.fftSize) {
                myFftBand = bandi;
                break;
            }
            ++bandi;
        }

        int bs = m_parameters.fftSize / 2 + 1;
        int channels = m_parameters.channels;
        double ratio = double(outhop) / double(inhop);

        int lowest = configuration.fftBandLimits[myFftBand].b0min;
        int highest = configuration.fftBandLimits[myFftBand].b1max;
        
        if (m_log.getDebugLevel() > 0 && !m_reported) {
            m_log.log(1, "PhaseAdvance: for fftSize and bins",
                      m_parameters.fftSize, bs);
            m_log.log(1, "PhaseAdvance: channels", channels);
            m_log.log(1, "PhaseAdvance: widest bin range for this size",
                      lowest, highest);
            m_log.log(1, "PhaseAdvance: widest freq range for this size",
                      configuration.fftBandLimits[myFftBand].f0min,
                      configuration.fftBandLimits[myFftBand].f1max);
            m_log.log(1, "PhaseAdvance: initial inhop and outhop",
                      inhop, outhop);
            m_log.log(1, "PhaseAdvance: initial ratio", ratio);
            m_reported = true;
        }
        
        for (int c = 0; c < channels; ++c) {
            for (int i = lowest; i <= highest; ++i) {
                m_currentPeaks[c][i] = i;
            }
            for (int i = 0; i < guidance[c]->phaseLockBandCount; ++i) {
                const auto &band = guidance[c]->phaseLockBands[i];
                int startBin = binForFrequency
                    (band.f0, m_parameters.fftSize, m_parameters.sampleRate);
                int endBin = binForFrequency
                    (band.f1, m_parameters.fftSize, m_parameters.sampleRate);
                if (startBin > highest || endBin < lowest) continue;
                if (endBin > highest) endBin = highest;
                int count = endBin - startBin + 1;
                if (count < 1) continue;
                m_peakFinder.nearest(mag[c] + startBin, size_t(count),
                                     size_t(band.p), startBin,
                                     m_currentPeaks[c] + startBin);
            }
            m_peakFinder.nearest(prevMag[c] + lowest,
                                 size_t(highest - lowest + 1), 1, lowest,
                                 m_prevPeaks[c] + lowest);
        }

        if (channels > 1) {
            for (int i = lowest; i <= highest; ++i) {
                int gc = 0;
                float gmag = mag[0][i];
                for (int c = 1; c < channels; ++c) {
                    if (mag[c][i] > gmag) {
                        gmag = mag[c][i];
                        gc = c;
                    }
                }
                m_greatestChannel[i] = gc;
            }
        } else {
            v_zero(m_greatestChannel, bs);
        }

        const size_t count = size_t(highest - lowest + 1);
        const float omegaFactor =
            float(2.0 * M_PI * double(inhop) / double(m_parameters.fftSize));
        for (int c = 0; c < channels; ++c) {
            evenflow::kernels::advance_phases
                ({ phase[c] + lowest, m_prevInPhase[c] + lowest,
                   m_prevOutPhase[c] + lowest, omegaFactor, float(ratio),
                   size_t(lowest) },
                 m_unlocked[c] + lowest, count);
            m_channelLock[size_t(c)] = binsIn(guidance[c]->channelLock);
        }

        for (int c = 0; c < channels; ++c) {
            const Guide::Guidance *g = guidance[c];
            const Bins phaseReset = binsIn(g->phaseReset);
            const Bins kick = binsIn(g->kick);
            const Bins highUnlocked = binsIn(g->highUnlocked);
            const Bins otherReset = usingMidSide && channels == 2 && c == 0 ?
                binsIn(guidance[1]->phaseReset) : Bins();
            const Bins channelLock = m_channelLock[size_t(c)];

            // Everything that depends on the frequency alone changes only at
            // these bins
            int edges[16];
            int edgeCount = 0;
            auto addEdge = [&](int bin) {
                edges[edgeCount++] = std::min(std::max(bin, lowest), highest + 1);
            };
            addEdge(lowest);
            addEdge(highest + 1);
            for (const Bins &bins :
                     { phaseReset, kick, highUnlocked, otherReset, channelLock }) {
                addEdge(bins.from);
                addEdge(bins.to);
            }
            for (int b = 0; b + 1 < g->phaseLockBandCount; ++b) {
                addEdge(firstBinAbove(g->phaseLockBands[b].f1));
            }
            std::sort(edges, edges + edgeCount);

            int phaseLockBand = 0;
            for (int e = 0; e + 1 < edgeCount; ++e) {
                const int from = edges[e], to = edges[e + 1];
                if (from == to) continue;
                const double f = frequencyForBin
                    (from, m_parameters.fftSize, m_parameters.sampleRate);
                while (f > g->phaseLockBands[phaseLockBand].f1 &&
                       phaseLockBand + 1 < g->phaseLockBandCount) {
                    ++phaseLockBand;
                }
                if (phaseReset.has(from) || kick.has(from) ||
                    otherReset.has(from)) {
                    std::copy(phase[c] + from, phase[c] + to, outPhase[c] + from);
                } else if (inhop == outhop || highUnlocked.has(from)) {
                    std::copy(m_unlocked[c] + from, m_unlocked[c] + to,
                              outPhase[c] + from);
                } else {
                    lockPhases(outPhase[c], phase, c, from, to,
                               float(g->phaseLockBands[phaseLockBand].beta),
                               channels > 1 && channelLock.has(from));
                }
            }
            evenflow::kernels::wrap_phases
                (outPhase[c] + lowest, outPhase[c] + lowest, count);
        }
                
        for (int c = 0; c < channels; ++c) {
            v_copy(m_prevInPhase[c] + lowest, phase[c] + lowest, int(count));
            v_copy(m_prevOutPhase[c] + lowest, outPhase[c] + lowest, int(count));
        }
    }

    void setDebugLevel(int debugLevel) {
        m_log.setDebugLevel(debugLevel);
    }
    
protected:
    Parameters m_parameters;
    Log m_log;
    int m_binCount;
    evenflow::kernels::PeakFinder m_peakFinder;
    int **m_currentPeaks;
    int **m_prevPeaks;
    int *m_greatestChannel;
    process_t **m_prevInPhase;
    process_t **m_prevOutPhase;
    process_t **m_unlocked;
    bool m_reported;

    // The bins from `from` up to but not including `to`
    struct Bins {
        int from = 0;
        int to = 0;
        bool has(int bin) const { return bin >= from && bin < to; }
    };
    std::vector<Bins> m_channelLock; // of each channel

    double frequencyOf(int bin) const {
        return frequencyForBin(bin, m_parameters.fftSize, m_parameters.sampleRate);
    }

    // The first bin at or above a frequency, which is limited to the spectrum
    int firstBinFrom(double f) const {
        if (!(f > 0.0)) return 0;
        const double bin = f * double(m_parameters.fftSize) / m_parameters.sampleRate;
        if (bin >= double(m_binCount)) return m_binCount;
        int b = int(std::ceil(bin));
        while (b > 0 && frequencyOf(b - 1) >= f) --b;
        while (b < m_binCount && frequencyOf(b) < f) ++b;
        return b;
    }

    int firstBinAbove(double f) const {
        int b = firstBinFrom(f);
        while (b < m_binCount && frequencyOf(b) <= f) ++b;
        return b;
    }

    Bins binsIn(const Guide::Range &r) const {
        Bins bins;
        if (r.present) {
            bins.from = firstBinFrom(r.f0);
            bins.to = std::max(bins.from, firstBinFrom(r.f1));
        }
        return bins;
    }

    // Has bins `from` to `to` follow the peak nearest to them, which may be that
    // of the loudest channel
    void lockPhases(process_t *out, const process_t *const *phase, int c,
                    int from, int to, float beta, bool channelLock) {
        for (int i = from; i < to; ++i) {
            const int peak = m_currentPeaks[c][i];
            const int prevPeak = m_prevPeaks[c][peak];
            int peakCh = c;
            if (channelLock) {
                const int other = m_greatestChannel[i];
                if (other != c && m_channelLock[size_t(other)].has(i)) {
                    const int otherPeak = m_currentPeaks[other][i];
                    if (m_prevPeaks[other][otherPeak] == prevPeak) {
                        peakCh = other;
                    }
                }
            }
            const process_t peakAdvance =
                m_unlocked[peakCh][peak] - m_prevOutPhase[peakCh][peak];
            out[i] = m_prevOutPhase[peakCh][prevPeak] + peakAdvance +
                beta * (phase[c][i] - phase[peakCh][peak]);
        }
    }

    GuidedPhaseAdvance(const GuidedPhaseAdvance &) =delete;
    GuidedPhaseAdvance &operator=(const GuidedPhaseAdvance &) =delete;
};

}

#endif
