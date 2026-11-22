#ifndef SOUNDLEVEL_LOCATIONCORRECTION_H
#define SOUNDLEVEL_LOCATIONCORRECTION_H

#include "weighting.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <array>
#include <cmath>
#include <limits>

namespace soundlevel {

//! One third-octave band of a measured location transfer.
struct LocationBand
{
    double frequencyHz = 0;
    //! Level at the target position minus the level at the monitoring position.
    double transferDb = 0;
    //! Level at the monitoring position, used to weight the transfer per curve.
    double monitorDb = 0;

    bool operator==(const LocationBand &other) const
    {
        return frequencyHz == other.frequencyHz && transferDb == other.transferDb &&
               monitorDb == other.monitorDb;
    }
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

    bool enabled = false;
    QString method;
    QString measurementLocation;
    QString referenceLocation;
    QString evidence;
    QVector<LocationBand> bands;
    //! Explicit per-curve corrections, used when a peer reports them directly
    //! instead of a transfer. They take precedence over the bands.
    QHash<int, double> curveDb;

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
            const double weighting = Weighting::magnitudeDb(curve, band.frequencyHz);
            if (!std::isfinite(weighting))
                continue;
            const long double weight = std::pow(10.0L,
                (static_cast<long double>(band.monitorDb) + 2.0L * weighting) / 10.0L);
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
        result.enabled = object.value("enabled").toBool();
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
