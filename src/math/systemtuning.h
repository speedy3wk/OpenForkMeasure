#ifndef MATH_SYSTEMTUNING_H
#define MATH_SYSTEMTUNING_H

#include <vector>
#include <QPointF>
#include "complex.h"

namespace math::tuning {

// Analog peaking section used by FilterSource; s = j * f / fc.
Complex peakingResponse(const Complex &s, float gainDb, float q) noexcept;
float peakingGainDb(float frequency, float centre, float gainDb, float q) noexcept;

// Target traces are straight lines between points on a logarithmic frequency axis.
float targetDb(const std::vector<QPointF> &points, float frequency) noexcept;

struct EqPoint {
    float frequency;
    float magnitudeDb;
    float coherence;
};

struct EqLimits {
    float lowHz = 40.f;
    float highHz = 16000.f;
    float maxBoostDb = 3.f;
    float maxCutDb = 12.f;
    float minQ = 0.5f;
    float maxCutQ = 8.f;
    float maxBoostQ = 2.f;
    float minimumCoherence = 0.8f;
    float minimumCoherentCoverage = 0.8f;
    float toleranceDb = 1.f;
    unsigned maxFilters = 8;
};

struct EqFilter {
    float frequency;
    float gainDb;
    float q;
};

struct EqProposal {
    std::vector<EqFilter> filters;
    float levelOffsetDb = 0.f;
    float initialRmsDb = 0.f;
    float residualRmsDb = 0.f;
    float worstResidualDb = 0.f;
    float worstResidualHz = 0.f;
    unsigned validBands = 0;
    unsigned bands = 0;
    bool valid = false;
    bool withinTolerance = false;
};

// Fits bounded peaking filters to the 1/6-octave power-smoothed deviation from the target shape.
// The broadband level difference is removed first. Bands without enough coherent coverage are
// left untouched, and dips narrower than 1/3 octave are never boosted.
EqProposal proposeEq(const std::vector<EqPoint> &points, const std::vector<QPointF> &target,
                     const EqLimits &limits = {});

struct AlignmentBin {
    float frequency;
    Complex top;
    Complex sub;
    float coherence;
};

struct Alignment {
    bool valid = false;
    float delayMs = 0.f;          // positive: delay the sub, negative: delay the top
    bool invertSub = false;
    float summationDb = 0.f;      // relative to a perfectly coherent sum in the band
    float currentSummationDb = 0.f;
    float phaseDifferenceDeg = 0.f;
    unsigned bins = 0;
};

// Searches the sub delay and polarity that maximise the summed energy in the crossover band.
Alignment alignTopSub(const std::vector<AlignmentBin> &bins, float lowHz, float highHz,
                      float maxDelayMs, float minimumCoherence = 0.5f);

} // namespace math::tuning

#endif // MATH_SYSTEMTUNING_H
