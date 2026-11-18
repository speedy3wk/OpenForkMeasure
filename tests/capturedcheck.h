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

namespace testsupport {

// Writes a short synthetic calibrator capture for the prepared point and documents it as its pre-check.
inline bool recordCapturedPreCheck(soundlevel::Workspace &workspace, const QString &sessionPointId,
                                   const QString &directory, QVariantMap documentation, float level = 0.0025f)
{
    using namespace soundlevel;
    QVariantMap point;
    QString sessionId;
    for (const auto &session : workspace.sessions()) {
        for (const auto &entry : session.toMap().value("points").toList()) {
            if (entry.toMap().value("id").toString() == sessionPointId) {
                point = entry.toMap();
                sessionId = session.toMap().value("id").toString();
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
        TimeSeriesArchive archive(path, {QUuid(sessionId), QUuid(sessionPointId), rate, scale});
        if (!archive.open())
            return false;
        SourceArchiveStart start{QUuid(snapshot.value("sourceId").toString()),
            snapshot.value("chain").toObject().value("sourceSnapshot").toObject(),
            2, 1, FieldCheckConfiguration{FieldCheckConfiguration::Phase::Pre, 94.0, 1.0}};
        if (!archive.recordSourceStart(start))
            return false;
        FieldCheckAccumulator accumulator(rate, scale, *start.fieldCheck);
        const std::vector<float> samples(rate / 20, level);
        accumulator.addSamples(samples.data(), samples.size());
        const auto energy = accumulator.result().energy;
        EnergyInterval interval;
        interval.sampleCount = energy.sampleCount;
        interval.sumSquaredFullScale = energy.sumSquaredFullScale;
        interval.peakFullScale = energy.peakFullScale;
        interval.clippedSampleCount = energy.clippedSampleCount;
        SourceArchiveClosure closure;
        closure.sourceId = start.sourceId;
        closure.sourceSnapshot = start.sourceSnapshot;
        closure.channelCount = 2;
        closure.channel = 1;
        closure.observedFrames = samples.size();
        if (!archive.append({interval}) || !archive.finalize(closure) ||
            !archive.recordFieldCheck(accumulator.result()))
            return false;
    }
    const auto inspected = workspace.inspectCapturedPreCheck(sessionPointId, path);
    if (inspected.isEmpty())
        return false;
    // The observation must lie after the preparation and be complete before now.
    const auto duration = inspected.value("durationSeconds").toDouble();
    QTest::qWait(static_cast<int>(duration * 1000) + 5);
    documentation.insert("observedUtc", QDateTime::currentDateTimeUtc()
                                            .addMSecs(-static_cast<qint64>(duration * 1000) - 2)
                                            .toString(Qt::ISODateWithMs));
    documentation.insert("confirmedForThisMeasurement", true);
    return workspace.recordCapturedPreCheck(sessionPointId, path, inspected.value("digest").toString(), documentation);
}

} // namespace testsupport

#endif // TESTS_CAPTUREDCHECK_H
