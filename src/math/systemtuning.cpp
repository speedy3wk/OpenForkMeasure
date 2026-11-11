#include "systemtuning.h"

#include <algorithm>
#include <cmath>


namespace math::tuning {

namespace {

constexpr double PI = 3.14159265358979323846;
constexpr double SMOOTHING_OCTAVES = 1.0 / 6.0;
constexpr double GRID_OCTAVES = 1.0 / 24.0;
// Smoothing widens features by up to its own width, so a real 1/3-octave dip appears wider.
constexpr double MIN_BOOST_OCTAVES = 1.0 / 3.0 + SMOOTHING_OCTAVES;
// Resonance decay: T60 ~= 2.2 * Q / f. Boosts must decay by 60 dB within 500 ms.
constexpr double MAX_BOOST_T60 = 0.5;

struct Band {
    double frequency;
    double deviation;
    double coherence;
    bool valid;
};

double qForOctaves(double octaves) noexcept
{
    auto r = std::pow(2.0, octaves);
    return std::sqrt(r) / (r - 1.0);
}

double rms(const std::vector<Band> &bands, const std::vector<double> &residual)
{
    double sum = 0;
    unsigned count = 0;
    for (std::size_t i = 0; i < bands.size(); ++i) {
        if (bands[i].valid) {
            sum += residual[i] * residual[i];
            ++count;
        }
    }
    return count ? std::sqrt(sum / count) : 0.0;
}

} // namespace

Complex peakingResponse(const Complex &s, float gainDb, float q) noexcept
{
    float a = std::pow(10.f, gainDb / 40.f);
    Complex numerator = s * s + (s * a) / q + 1;
    Complex denominator = s * s + s / (a * q) + 1;
    return numerator / denominator;
}

float peakingGainDb(float frequency, float centre, float gainDb, float q) noexcept
{
    auto response = peakingResponse(Complex::i * (frequency / centre), gainDb, q);
    return 20.f * std::log10(response.abs());
}

float targetDb(const std::vector<QPointF> &points, float frequency) noexcept
{
    if (points.empty()) {
        return 0.f;
    }
    if (frequency <= points.front().x()) {
        return points.front().y();
    }
    if (frequency >= points.back().x()) {
        return points.back().y();
    }
    auto next = std::upper_bound(points.begin(), points.end(), frequency, [](float f, const QPointF &p) {
        return f < p.x();
    });
    auto previous = next - 1;
    if (next->x() <= previous->x()) {
        return next->y();
    }
    auto t = std::log(frequency / previous->x()) / std::log(next->x() / previous->x());
    return previous->y() + t * (next->y() - previous->y());
}

EqProposal proposeEq(const std::vector<EqPoint> &points, const std::vector<QPointF> &target,
                     const EqLimits &limits)
{
    EqProposal result;
    if (points.empty() || limits.lowHz <= 0 || limits.highHz <= limits.lowHz) {
        return result;
    }

    std::vector<EqPoint> sorted = points;
    std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) {
        return a.frequency < b.frequency;
    });

    std::vector<Band> bands;
    auto halfWindow = std::pow(2.0, SMOOTHING_OCTAVES / 2);
    for (double f = limits.lowHz; f <= limits.highHz * (1 + 1e-9); f *= std::pow(2.0, GRID_OCTAVES)) {
        auto begin = std::lower_bound(sorted.begin(), sorted.end(), f / halfWindow, [](const auto &p, double v) {
            return p.frequency < v;
        });
        double power = 0, coherence = 0;
        unsigned count = 0, finiteCount = 0;
        for (auto it = begin; it != sorted.end() && it->frequency <= f * halfWindow; ++it) {
            if (!std::isfinite(it->magnitudeDb) || !std::isfinite(it->coherence)) {
                continue;
            }
            ++finiteCount;
            if (it->coherence < limits.minimumCoherence) {
                continue;
            }
            power += std::pow(10.0, it->magnitudeDb / 10.0);
            coherence += std::min(it->coherence, 1.0f);
            ++count;
        }
        Band band {f, 0, 0, false};
        if (count && double(count) / finiteCount >= limits.minimumCoherentCoverage) {
            band.coherence = coherence / count;
            band.deviation = 10 * std::log10(power / count) - targetDb(target, f);
            band.valid = band.coherence >= limits.minimumCoherence && std::isfinite(band.deviation);
        }
        bands.push_back(band);
    }

    result.bands = static_cast<unsigned>(bands.size());
    std::vector<const Band *> valid;
    double weightSum = 0;
    for (const auto &band : bands) {
        if (band.valid) {
            valid.push_back(&band);
            weightSum += band.coherence;
        }
    }
    result.validBands = static_cast<unsigned>(valid.size());
    if (!result.bands || result.validBands * 2 < result.bands || weightSum <= 0) {
        return result;
    }
    // Weighted median: the level reference must not be pulled by the resonances being corrected.
    std::sort(valid.begin(), valid.end(), [](const Band *a, const Band *b) {
        return a->deviation < b->deviation;
    });
    double offset = valid.back()->deviation, accumulated = 0;
    for (const auto *band : valid) {
        accumulated += band->coherence;
        if (accumulated >= weightSum / 2) {
            offset = band->deviation;
            break;
        }
    }
    result.levelOffsetDb = static_cast<float>(offset);

    std::vector<double> residual(bands.size(), 0.0);
    std::vector<double> boost(bands.size(), 0.0);
    for (std::size_t i = 0; i < bands.size(); ++i) {
        residual[i] = bands[i].valid ? bands[i].deviation - offset : 0.0;
    }
    result.initialRmsDb = static_cast<float>(rms(bands, residual));

    std::vector<bool> excluded(bands.size(), false);
    auto currentRms = result.initialRmsDb;
    for (std::size_t attempt = 0; attempt < bands.size() && result.filters.size() < limits.maxFilters; ++attempt) {
        std::size_t peak = bands.size();
        double peakValue = limits.toleranceDb;
        for (std::size_t i = 0; i < bands.size(); ++i) {
            if (bands[i].valid && !excluded[i] && std::abs(residual[i]) > peakValue) {
                peak = i;
                peakValue = std::abs(residual[i]);
            }
        }
        if (peak == bands.size()) {
            break;
        }

        const bool cut = residual[peak] > 0;
        auto sameRegion = [&](std::size_t i) {
            return bands[i].valid && (residual[i] > 0) == cut && std::abs(residual[i]) >= peakValue / 2;
        };
        std::size_t left = peak, right = peak;
        while (left > 0 && sameRegion(left - 1)) {
            --left;
        }
        while (right + 1 < bands.size() && sameRegion(right + 1)) {
            ++right;
        }
        auto octaves = std::max(GRID_OCTAVES, (right - left) * GRID_OCTAVES);
        // A boost must not fill the shoulders of a narrow dip that was already rejected.
        bool containsDeeperDip = false;
        for (auto i = left; i <= right; ++i) {
            containsDeeperDip |= std::abs(residual[i]) > peakValue + 1e-6;
        }
        if (!cut && (octaves + 1e-9 < MIN_BOOST_OCTAVES || containsDeeperDip)) {
            for (auto i = left; i <= right; ++i) {
                excluded[i] = true;
            }
            continue;
        }

        const auto frequency = bands[peak].frequency;
        auto q = qForOctaves(octaves);
        double gain;
        if (cut) {
            q = std::clamp<double>(q, limits.minQ, limits.maxCutQ);
            gain = -std::min<double>(peakValue, limits.maxCutDb);
        } else {
            auto maxQ = std::min<double>(limits.maxBoostQ, MAX_BOOST_T60 * frequency / 2.2);
            q = std::clamp<double>(q, limits.minQ, std::max<double>(limits.minQ, maxQ));
            auto headroom = limits.maxBoostDb - *std::max_element(boost.begin(), boost.end());
            gain = std::min<double>({peakValue, limits.maxBoostDb, headroom});
            if (gain <= 0.05) {
                excluded[peak] = true;
                continue;
            }
        }

        std::vector<double> candidate(residual), candidateBoost(boost);
        for (std::size_t i = 0; i < bands.size(); ++i) {
            auto response = peakingGainDb(bands[i].frequency, frequency, gain, q);
            candidateBoost[i] += response;
            if (bands[i].valid) {
                candidate[i] += response;
            }
        }
        if (*std::max_element(candidateBoost.begin(), candidateBoost.end()) > limits.maxBoostDb + 0.01) {
            excluded[peak] = true;
            continue;
        }
        auto candidateRms = rms(bands, candidate);
        if (candidateRms >= currentRms - 1e-3) {
            excluded[peak] = true;
            continue;
        }
        residual.swap(candidate);
        boost.swap(candidateBoost);
        currentRms = static_cast<float>(candidateRms);
        result.filters.push_back({static_cast<float>(frequency), static_cast<float>(gain), static_cast<float>(q)});
    }

    result.residualRmsDb = currentRms;
    for (std::size_t i = 0; i < bands.size(); ++i) {
        if (bands[i].valid && std::abs(residual[i]) > result.worstResidualDb) {
            result.worstResidualDb = static_cast<float>(std::abs(residual[i]));
            result.worstResidualHz = static_cast<float>(bands[i].frequency);
        }
    }
    result.withinTolerance = result.worstResidualDb <= limits.toleranceDb;
    result.valid = true;
    return result;
}

Alignment alignTopSub(const std::vector<AlignmentBin> &bins, float lowHz, float highHz,
                      float maxDelayMs, float minimumCoherence)
{
    Alignment result;
    if (!std::isfinite(lowHz) || !std::isfinite(highHz) || lowHz <= 0 || highHz <= lowHz ||
            !std::isfinite(maxDelayMs) || maxDelayMs < 0 ||
            !std::isfinite(minimumCoherence) || minimumCoherence < 0 || minimumCoherence > 1) {
        return result;
    }

    struct Weighted {
        double frequency;
        Complex top;
        Complex sub;
        double weight;
    };
    std::vector<Weighted> band;
    double norm = 0;
    for (const auto &bin : bins) {
        if (!std::isfinite(bin.frequency) || bin.frequency < lowHz || bin.frequency > highHz ||
                !std::isfinite(bin.coherence) || bin.coherence < minimumCoherence || bin.coherence > 1 ||
                !std::isfinite(bin.top.real) || !std::isfinite(bin.top.imag) ||
                !std::isfinite(bin.sub.real) || !std::isfinite(bin.sub.imag)) {
            continue;
        }
        double weight = bin.coherence / bin.frequency;
        if (!std::isfinite(weight) || weight <= 0)
            continue;
        band.push_back({bin.frequency, bin.top, bin.sub, weight});
        auto sum = static_cast<double>(bin.top.abs()) + bin.sub.abs();
        norm += weight * sum * sum;
    }

    result.bins = static_cast<unsigned>(band.size());
    if (band.size() < 3 || !std::isfinite(norm) || norm <= 0) {
        return result;
    }

    auto efficiency = [&](double delayMs, double polarity) {
        double energy = 0;
        for (const auto &b : band) {
            auto rotation = -2 * PI * b.frequency * delayMs / 1000.0;
            Complex shifted = b.sub.rotate(static_cast<float>(rotation)) * static_cast<float>(polarity);
            energy += b.weight * (b.top + shifted).absSquared();
        }
        return energy / norm;
    };

    constexpr double step = 0.02;
    const int steps = static_cast<int>(std::floor(maxDelayMs / step + 1e-9));
    double best = -1, bestDelay = 0, bestPolarity = 1;
    for (int k = 0; k <= steps; ++k) {
        for (int sign : {1, -1}) {
            if (k == 0 && sign < 0) {
                continue;
            }
            for (double polarity : {1.0, -1.0}) {
                auto delay = sign * k * step;
                auto value = efficiency(delay, polarity);
                if (value > best + 1e-9) {
                    best = value;
                    bestDelay = delay;
                    bestPolarity = polarity;
                }
            }
        }
    }
    if (!std::isfinite(best) || best < 0)
        return result;

    double phaseReal = 0, phaseImag = 0;
    for (const auto &b : band) {
        auto rotation = -2 * PI * b.frequency * bestDelay / 1000.0;
        Complex shifted = b.sub.rotate(static_cast<float>(rotation)) * static_cast<float>(bestPolarity);
        auto difference = b.top * shifted.conjugate();
        auto magnitude = difference.abs();
        if (magnitude > 0) {
            phaseReal += b.weight * difference.real / magnitude;
            phaseImag += b.weight * difference.imag / magnitude;
        }
        if (!std::isfinite(phaseReal) || !std::isfinite(phaseImag))
            return result;
    }

    result.valid = true;
    result.delayMs = static_cast<float>(bestDelay);
    result.invertSub = bestPolarity < 0;
    result.summationDb = static_cast<float>(10 * std::log10(std::max(best, 1e-12)));
    result.currentSummationDb = static_cast<float>(10 * std::log10(std::max(efficiency(0, 1), 1e-12)));
    result.phaseDifferenceDeg = static_cast<float>(std::atan2(phaseImag, phaseReal) * 180 / PI);
    return result;
}

} // namespace math::tuning
