#ifndef TESTS_CAPTUREDCHECK_H
#define TESTS_CAPTUREDCHECK_H

#include <QDateTime>
#include <QDir>
#include <QJsonObject>
#include <QTest>
#include <QUuid>
#include <QVariantMap>
#include <vector>

#include "math/fieldcheckaccumulator.h"
#include "storage/timeseriesarchive.h"
#include "workspace/workspace.h"

namespace testsupport
{

// Writes a short synthetic calibrator capture for the prepared point and documents it as its pre-check.
inline bool recordCapturedPreCheck(workspace::Workspace& workspace, const QString& measurementPointId,
                                   const QString& directory, QVariantMap documentation, float level = 0.0025f)
{
    QVariantMap point;
    QString measurementId;
    for (const auto& measurement : workspace.measurements()) {
        for (const auto& entry : measurement.toMap().value("points").toList()) {
            if (entry.toMap().value("id").toString() == measurementPointId) {
                point = entry.toMap();
                measurementId = measurement.toMap().value("id").toString();
            }
        }
    }
    if (point.isEmpty())
        return false;
    const auto path = QDir(directory).filePath("pre-check-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
    const auto snapshot = QJsonObject::fromVariantMap(point.value("snapshot").toMap());
    constexpr int rate = 8000;
    constexpr double scale = 200;
    {
        storage::TimeSeriesArchive archive(path, {QUuid(measurementId), QUuid(measurementPointId), rate, scale});
        if (!archive.open())
            return false;
        storage::SourceArchiveStart start{
            QUuid(snapshot.value("sourceId").toString()),
            snapshot.value("chain").toObject().value("sourceSnapshot").toObject(), 2, 1,
            math::FieldCheckConfiguration{math::FieldCheckConfiguration::Phase::Pre, 94.0, 1.0}};
        if (!archive.recordSourceStart(start))
            return false;
        math::FieldCheckAccumulator accumulator(rate, scale, *start.fieldCheck);
        const std::vector<float> samples(rate / 20, level);
        accumulator.addSamples(samples.data(), samples.size());
        const auto energy = accumulator.result().energy;
        math::EnergyInterval interval;
        interval.sampleCount = energy.sampleCount;
        interval.sumSquaredFullScale = energy.sumSquaredFullScale;
        interval.peakFullScale = energy.peakFullScale;
        interval.clippedSampleCount = energy.clippedSampleCount;
        storage::SourceArchiveClosure closure;
        closure.sourceId = start.sourceId;
        closure.sourceSnapshot = start.sourceSnapshot;
        closure.channelCount = 2;
        closure.channel = 1;
        closure.observedFrames = samples.size();
        if (!archive.append({interval}) || !archive.finalize(closure) ||
            !archive.recordFieldCheck(accumulator.result()))
            return false;
    }
    const auto inspected = workspace.inspectCapturedPreCheck(measurementPointId, path);
    if (inspected.isEmpty())
        return false;
    // The observation must lie after the preparation and be complete before now.
    const auto duration = inspected.value("durationSeconds").toDouble();
    QTest::qWait(static_cast<int>(duration * 1000) + 5);
    documentation.insert("observedUtc", QDateTime::currentDateTimeUtc()
                                            .addMSecs(-static_cast<qint64>(duration * 1000) - 2)
                                            .toString(Qt::ISODateWithMs));
    documentation.insert("confirmedForThisMeasurement", true);
    return workspace.recordCapturedPreCheck(measurementPointId, path, inspected.value("digest").toString(),
                                            documentation);
}

} // namespace testsupport

#endif // TESTS_CAPTUREDCHECK_H
