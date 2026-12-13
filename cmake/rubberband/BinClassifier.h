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
// we build (see cmake/ThirdParty.cmake). It classifies bins as the original does,
// by comparing the median of each bin over time with the median around it over
// frequency, but keeps the history in flat arrays and takes the medians of many
// bins at once, and its reset() does not allocate. The original keeps a filter
// object with two allocations of its own for every bin.

#ifndef RUBBERBAND_BIN_CLASSIFIER_H
#define RUBBERBAND_BIN_CLASSIFIER_H

#include <evenflow/kernels/median.hpp>

#include "../common/Profiler.h"
#include "../common/sysutils.h"

#include <algorithm>
#include <vector>

namespace RubberBand {

class BinClassifier
{
public:
    enum class Classification {
        Harmonic = 0,
        Percussive = 1,
        Residual = 2
    };

    struct Parameters {
        int binCount;
        int horizontalFilterLength;
        int horizontalFilterLag;
        int verticalFilterLength;
        double harmonicThreshold;
        double percussiveThreshold;
        Parameters(int _binCount, int _horizontalFilterLength,
                   int _horizontalFilterLag, int _verticalFilterLength,
                   double _harmonicThreshold, double _percussiveThreshold) :
            binCount(_binCount),
            horizontalFilterLength(_horizontalFilterLength),
            horizontalFilterLag(_horizontalFilterLag),
            verticalFilterLength(_verticalFilterLength),
            harmonicThreshold(_harmonicThreshold),
            percussiveThreshold(_percussiveThreshold) { }
    };

    BinClassifier(Parameters parameters) :
        m_parameters(parameters),
        m_overTime(size_t(parameters.binCount), size_t(parameters.horizontalFilterLength)),
        m_overFrequency(size_t(parameters.binCount)),
        m_hf(size_t(parameters.binCount)),
        m_vf(size_t(parameters.binCount) * size_t(parameters.horizontalFilterLag + 1)),
        m_row(0) { }

    void reset() {
        m_overTime.reset();
        std::fill(m_vf.begin(), m_vf.end(), 0.f);
        m_row = 0;
    }

    void classify(const process_t *const mag, // input, of at least binCount bins
                  Classification *classification) // output, of binCount bins
    {
        Profiler profiler("BinClassifier::classify");

        // The medians over frequency are those of horizontalFilterLag calls
        // ago: zeros to begin with.
        const int n = m_parameters.binCount;
        const int rows = m_parameters.horizontalFilterLag + 1;
        m_overTime.push(mag, m_hf.data());
        m_overFrequency.filter(mag, m_vf.data() + size_t(m_row) * size_t(n));
        m_row = (m_row + 1) % rows;

        const float *const hf = m_hf.data();
        const float *const vf = m_vf.data() + size_t(m_row) * size_t(n);
        const float eps = 1.0e-7f;
        const float harmonic = float(m_parameters.harmonicThreshold);
        const float percussive = float(m_parameters.percussiveThreshold);
        for (int i = 0; i < n; ++i) {
            const bool isHarmonic = hf[i] > harmonic * (vf[i] + eps);
            const bool isPercussive = vf[i] > percussive * (hf[i] + eps);
            classification[i] =
                isHarmonic ? Classification::Harmonic :
                isPercussive ? Classification::Percussive : Classification::Residual;
        }
    }

protected:
    Parameters m_parameters;
    evenflow::kernels::MedianOverTime m_overTime;
    evenflow::kernels::MedianOverFrequency m_overFrequency;
    std::vector<float> m_hf;
    std::vector<float> m_vf;
    int m_row;

    BinClassifier(const BinClassifier &) =delete;
    BinClassifier &operator=(const BinClassifier &) =delete;
};

}

#endif
