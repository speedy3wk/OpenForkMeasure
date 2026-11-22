#ifndef SOUNDLEVEL_LOCATIONCORRECTION_H
#define SOUNDLEVEL_LOCATIONCORRECTION_H

#include "weighting.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace soundlevel {

//! One third-octave band of a measured location transfer.
struct LocationBand
{
    //! Fewest segments for which the reverse-arrangement test is defined (Bendat & Piersol, Table A.6).
    static constexpr int MinimumSegments = 10;

    double frequencyHz = 0;
    //! Level at the target position minus the level at the monitoring position.
    double transferDb = 0;
    //! Level at the monitoring position, used to weight the transfer per curve.
    double monitorDb = 0;
    //! Statistical quality of a captured band; all zero for a band without capture evidence.
    //! Independent estimates entering the band level: effective Welch averages times the
    //! number of independent bins of the band.
    double independentEstimates = 0;
    //! Equal time segments over which the band power was tested for a trend; 0 when untested.
    int segments = 0;
    //! Reverse arrangements of the segment powers (Bendat & Piersol, Eqs. 4.54-4.55).
    int reverseArrangements = 0;

    bool operator==(const LocationBand &other) const
    {
        return frequencyHz == other.frequencyHz && transferDb == other.transferDb &&
               monitorDb == other.monitorDb && independentEstimates == other.independentEstimates &&
               segments == other.segments && reverseArrangements == other.reverseArrangements;
    }

    bool tested() const { return segments >= MinimumSegments; }

    //! Two-sided p-value of "no trend" for the segment powers, by the normal approximation of the
    //! reverse-arrangement distribution. At 20 segments it reproduces the 5 % region (64, 125] of
    //! Bendat & Piersol, Table A.6. One for an untested band.
    double trendPValue() const
    {
        if (!tested())
            return 1.0;
        const double n = segments;
        const double mean = n * (n - 1.0) / 4.0;
        const double variance = n * (2.0 * n + 5.0) * (n - 1.0) / 72.0;
        return std::erfc(std::abs(reverseArrangements - mean) / std::sqrt(2.0 * variance));
    }

    //! Standard deviation of the band level in dB from random error, 4.343 / sqrt(n).
    //! Zero when the capture did not record its averages.
    double randomErrorDb() const
    {
        return independentEstimates > 0 ? 10.0 / std::log(10.0) / std::sqrt(independentEstimates) : 0.0;
    }

    QJsonObject toJson() const
    {
        return {{"frequencyHz", frequencyHz}, {"monitorDb", monitorDb},
                {"independentEstimates", independentEstimates}, {"segments", segments},
                {"reverseArrangements", reverseArrangements}};
    }

    //! Band of a capture spectrum; the transfer is determined later from two captures.
    static LocationBand fromJson(const QJsonObject &object)
    {
        LocationBand band;
        band.frequencyHz = object.value("frequencyHz").toDouble();
        band.monitorDb = object.value("monitorDb").toDouble();
        band.independentEstimates = object.value("independentEstimates").toDouble();
        band.segments = object.value("segments").toInt();
        band.reverseArrangements = object.value("reverseArrangements").toInt();
        return band;
    }
};

//! Verdict on whether the noise of a location capture stayed stationary.
struct LocationStationarity
{
    //! False when the capture was too short for the test, so nothing can be concluded.
    bool tested = false;
    //! Nominal centres of the bands whose power drifted during the capture.
    QVector<double> drifting;
    bool stationary() const { return tested && drifting.isEmpty(); }
};

//! Measured transfer from the monitoring position to the audience reference
//! position. The per-curve correction is derived from the bands, so every
//! weighting curve is corrected from the same measurement.
struct LocationCorrection
{
    //! Third-octave centres from 20 Hz to 20 kHz.
    static constexpr std::array<double, 31> BandFrequencies{{
        20.0, 25.0, 31.5, 40.0, 50.0, 63.0, 80.0, 100.0, 125.0, 160.0, 200.0,
        250.0, 315.0, 400.0, 500.0, 630.0, 800.0, 1000.0, 1250.0, 1600.0, 2000.0,
        2500.0, 3150.0, 4000.0, 5000.0, 6300.0, 8000.0, 10000.0, 12500.0, 16000.0, 20000.0}};
    static constexpr double MaximumTransferDb = 60.0;

    //! Exact base-ten midband frequency of a band (IEC 61260-1): 1 kHz * 10^((i - 17) / 10).
    //! The nominal centres above are labels; edges and weighting use the exact value.
    static double midbandHz(std::size_t index)
    {
        return 1000.0 * std::pow(10.0, (double(index) - 17.0) / 10.0);
    }

    //! Exact midband of a nominal centre; any other frequency is returned unchanged.
    static double exactFrequency(double nominalHz)
    {
        for (std::size_t i = 0; i < BandFrequencies.size(); ++i)
            if (BandFrequencies[i] == nominalHz)
                return midbandHz(i);
        return nominalHz;
    }

    bool enabled = false;
    QString method;
    QString measurementLocation;
    QString referenceLocation;
    QString evidence;
    QVector<LocationBand> bands;
    //! Explicit per-curve corrections, used when a peer reports them directly
    //! instead of a transfer. They take precedence over the bands.
    QHash<int, double> curveDb;

    //! Bands more than this far below the loudest one cannot move a power-weighted correction.
    static constexpr double RelevantRangeDb = 30.0;
    //! Family-wise error of the stationarity decision over all tested bands.
    static constexpr double StationarityAlpha = 0.05;

    //! Trend test of every band that matters for the correction (Bendat & Piersol, 10.3).
    //! A Bonferroni correction keeps the family-wise false-rejection rate at StationarityAlpha
    //! although up to 31 bands are tested at once.
    static LocationStationarity stationarity(const QVector<LocationBand> &bands)
    {
        LocationStationarity verdict;
        double loudest = -std::numeric_limits<double>::infinity();
        for (const auto &band : bands)
            loudest = std::max(loudest, band.monitorDb);
        QVector<const LocationBand *> relevant;
        for (const auto &band : bands)
            if (band.monitorDb >= loudest - RelevantRangeDb)
                relevant.append(&band);
        if (relevant.isEmpty())
            return verdict;
        for (const auto *band : relevant)
            if (!band->tested())
                return verdict;
        verdict.tested = true;
        const double threshold = StationarityAlpha / relevant.size();
        for (const auto *band : relevant)
            if (band->trendPValue() < threshold)
                verdict.drifting.append(band->frequencyHz);
        return verdict;
    }

    //! Transfer from the monitoring to the target capture: the band difference target - monitoring,
    //! carrying the monitoring level that weights it. Bands present in only one capture are dropped.
    static QVector<LocationBand> transfer(const QVector<LocationBand> &monitoring,
                                          const QVector<LocationBand> &target)
    {
        QVector<LocationBand> bands;
        for (const auto &reference : monitoring) {
            for (const auto &candidate : target) {
                if (candidate.frequencyHz != reference.frequencyHz)
                    continue;
                bands.append({reference.frequencyHz, candidate.monitorDb - reference.monitorDb,
                              reference.monitorDb});
                break;
            }
        }
        return bands;
    }

    //! Largest random error in dB of the transfer over the bands that matter, from the independent
    //! estimates of both captures. Zero when the captures carry none.
    static double transferErrorDb(const QVector<LocationBand> &monitoring,
                                  const QVector<LocationBand> &target)
    {
        double loudest = -std::numeric_limits<double>::infinity();
        for (const auto &band : monitoring)
            loudest = std::max(loudest, band.monitorDb);
        double worst = 0;
        for (const auto &reference : monitoring) {
            if (reference.monitorDb < loudest - RelevantRangeDb)
                continue;
            for (const auto &candidate : target) {
                if (candidate.frequencyHz != reference.frequencyHz)
                    continue;
                worst = std::max(worst, std::hypot(reference.randomErrorDb(), candidate.randomErrorDb()));
                break;
            }
        }
        return worst;
    }

    static QVector<LocationBand> bandsFromJson(const QJsonArray &array)
    {
        QVector<LocationBand> bands;
        for (const auto &value : array)
            bands.append(LocationBand::fromJson(value.toObject()));
        return bands;
    }

    bool isEmpty() const { return method.isEmpty() && bands.isEmpty() && curveDb.isEmpty(); }

    //! True when the bands describe a usable transfer; a direct measurement
    //! needs no bands and is always valid.
    bool valid() const
    {
        if (method == QStringLiteral("direct"))
            return true;
        if (method != QStringLiteral("transfer") || bands.isEmpty() ||
            bands.size() > int(BandFrequencies.size()))
            return false;
        for (const auto &band : bands) {
            if (!(band.frequencyHz > 0) || !std::isfinite(band.frequencyHz) ||
                !std::isfinite(band.transferDb) || std::abs(band.transferDb) > MaximumTransferDb ||
                !std::isfinite(band.monitorDb))
                return false;
        }
        return true;
    }

    //! Correction of one weighting curve, in dB. Zero when disabled, direct or
    //! without bands. The transfer is weighted by the monitoring spectrum and
    //! the curve, so a flat transfer yields the same correction for every curve.
    double correctionDb(Weighting::Curve curve) const
    {
        if (!enabled)
            return 0.0;
        if (const auto it = curveDb.constFind(int(curve)); it != curveDb.cend())
            return it.value();
        if (method != QStringLiteral("transfer") || bands.isEmpty())
            return 0.0;
        long double corrected = 0, reference = 0;
        for (const auto &band : bands) {
            // 20 log10 |W| is already the level of the power weighting |W|^2.
            const double weighting = Weighting::magnitudeDb(curve, exactFrequency(band.frequencyHz));
            if (!std::isfinite(weighting))
                continue;
            const long double weight = std::pow(10.0L,
                (static_cast<long double>(band.monitorDb) + weighting) / 10.0L);
            if (!(weight > 0) || !std::isfinite(static_cast<double>(weight)))
                continue;
            reference += weight;
            corrected += weight * std::pow(10.0L, static_cast<long double>(band.transferDb) / 10.0L);
        }
        if (!(reference > 0) || !(corrected > 0))
            return 0.0;
        return static_cast<double>(10.0L * std::log10(corrected / reference));
    }

    QJsonObject toJson() const
    {
        QJsonArray bandArray;
        for (const auto &band : bands)
            bandArray.append(QJsonObject{{"frequencyHz", band.frequencyHz},
                                         {"transferDb", band.transferDb},
                                         {"monitorDb", band.monitorDb}});
        QJsonObject curveObject;
        for (auto it = curveDb.cbegin(); it != curveDb.cend(); ++it)
            curveObject.insert(Weighting::curveName(Weighting::Curve(it.key())), it.value());
        return {{"enabled", enabled}, {"method", method},
                {"measurementLocation", measurementLocation},
                {"referenceLocation", referenceLocation},
                {"evidence", evidence}, {"bands", bandArray}, {"curveDb", curveObject}};
    }

    static LocationCorrection fromJson(const QJsonObject &object)
    {
        LocationCorrection result;
        // An absent flag keeps the correction active, as a stored transfer always was.
        result.enabled = object.value("enabled").toBool(true);
        result.method = object.value("method").toString();
        result.measurementLocation = object.value("measurementLocation").toString();
        result.referenceLocation = object.value("referenceLocation").toString();
        result.evidence = object.value("evidence").toString();
        for (const auto &value : object.value("bands").toArray()) {
            const auto band = value.toObject();
            result.bands.append({band.value("frequencyHz").toDouble(),
                                 band.value("transferDb").toDouble(),
                                 band.value("monitorDb").toDouble()});
        }
        const auto curves = object.value("curveDb").toObject();
        for (const auto curve : Weighting::allCurves) {
            const auto value = curves.value(Weighting::curveName(curve));
            if (value.isDouble())
                result.curveDb.insert(int(curve), value.toDouble());
        }
        return result;
    }
};

} // namespace soundlevel

#endif // SOUNDLEVEL_LOCATIONCORRECTION_H
