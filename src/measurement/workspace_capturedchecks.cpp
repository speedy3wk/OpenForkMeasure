#include "workspace.h"
#include "storage/timeseriesarchive.h"
#include "math/calibration.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <cmath>

namespace soundlevel {

void Workspace::setAcousticGainAdjuster(const AcousticGainAdjuster &adjuster)
{
    m_acousticGainAdjuster = adjuster;
}

QVariantMap Workspace::applyCapturedGain(const QString &sessionPointId, const QString &checkId, bool confirmed)
{
    clearError();
    if (!m_ready || !m_acousticGainAdjuster || !confirmed) {
        fail(tr("Confirm an explicit adjustment of the existing source gain with a ready source binding."));
        return {};
    }
    QJsonObject originalSource, adjustedSource;
    QString sourceId;
    bool adjusted = false;
    const auto replacementId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool saved = transact([&]() {
        QSqlQuery query(m_database);
        query.prepare("SELECT s.id,s.job_id,s.name,s.operator,s.state,p.point_id,p.snapshot,f.observation "
                      "FROM session_points p JOIN sessions s ON s.id=p.session_id "
                      "JOIN field_checks f ON f.session_point_id=p.id WHERE p.id=? AND f.id=?");
        query.addBindValue(sessionPointId);
        query.addBindValue(checkId);
        if (!query.exec() || !query.next())
            return fail(tr("Cannot read the documented acoustic pre-check: %1").arg(query.lastError().text()));
        const auto sessionId = query.value(0).toString();
        if (query.value(4).toString() != "preparing" || !requireUnrecordedPreparation(sessionId))
            return fail(tr("Only an unused preparation can be replaced after an acoustic gain adjustment."));
        QJsonParseError snapshotError, observationError;
        const auto snapshotDoc = QJsonDocument::fromJson(query.value(6).toString().toUtf8(), &snapshotError);
        const auto observationDoc = QJsonDocument::fromJson(query.value(7).toString().toUtf8(), &observationError);
        if (snapshotError.error != QJsonParseError::NoError || !snapshotDoc.isObject() ||
            observationError.error != QJsonParseError::NoError || !observationDoc.isObject())
            return fail(tr("The acoustic observation or chain snapshot is damaged."));
        const auto observation = observationDoc.object();
        const auto evidence = observation.value("evidence").toObject();
        if (observation.value("kind") != QJsonValue("captured-observation") ||
            observation.value("phase") != QJsonValue("pre") ||
            observation.value("inputComplete") != QJsonValue(true) ||
            observation.value("levelsAvailable") != QJsonValue(true) ||
            observation.value("stabilityAvailable") != QJsonValue(true) ||
            !evidence.value("deviationDb").isDouble())
            return fail(tr("A complete, unclipped captured pre-check with at least two valid one-second stability windows is required."));
        auto chain = snapshotDoc.object().value("chain").toObject();
        originalSource = chain.value("sourceSnapshot").toObject();
        sourceId = snapshotDoc.object().value("sourceId").toString();
        if (!originalSource.value("gain").isDouble() ||
            observation.value("sourceSnapshot").toObject() != originalSource ||
            !observation.value("pascalsPerFullScale").isDouble())
            return fail(tr("The documented observation must match the exact prepared source and pressure scale."));
        const auto scale = observation.value("pascalsPerFullScale").toDouble() *
                           std::pow(10.0, -evidence.value("deviationDb").toDouble() / 20.0);
        const auto gain = math::Calibration::gainDbFromPressureScale(scale);
        if (!std::isfinite(scale) || scale <= 0 || !std::isfinite(gain) || gain < -90 || gain > 90)
            return fail(tr("The observed acoustic adjustment is outside the source gain range (-90 to 90 dB)."));
        const auto jobId = query.value(1).toString();
        const auto name = query.value(2).toString();
        const auto operatorName = query.value(3).toString();
        const auto pointId = query.value(5).toString();
        query.finish();
        query.prepare("SELECT chain FROM points WHERE id=? AND job_id=?");
        query.addBindValue(pointId);
        query.addBindValue(jobId);
        if (!query.exec() || !query.next() ||
            QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object() != chain)
            return fail(tr("The job point changed; do not overwrite its newer measurement chain."));
        query.finish();
        QString error;
        if (!m_acousticGainAdjuster(sourceId, originalSource, gain, adjustedSource, error))
            return fail(tr("Cannot adjust the existing Measurement source: %1").arg(error));
        adjusted = true;
        auto expectedSource = originalSource;
        expectedSource["gain"] = adjustedSource.value("gain");
        if (adjustedSource != expectedSource || !adjustedSource.value("gain").isDouble() ||
            std::abs(adjustedSource.value("gain").toDouble() - gain) > 0.001)
            return fail(tr("The source changed unexpectedly during the acoustic gain adjustment."));
        chain["sourceSnapshot"] = adjustedSource;
        const auto appliedScale = math::Calibration::pressureScaleFromGainDb(adjustedSource.value("gain").toDouble());
        chain["acousticCalibration"] = QJsonObject{
            {"checkId", checkId}, {"capturedDigest", observation.value("capturedDigest")},
            {"pascalsPerFullScale", appliedScale}, {"assessment", "unassessed"},
            {"originalSessionId", sessionId}, {"requiresControlCheck", true}};
        query.prepare("UPDATE points SET chain=? WHERE id=? AND job_id=?");
        query.addBindValue(QString::fromUtf8(QJsonDocument(chain).toJson(QJsonDocument::Compact)));
        query.addBindValue(pointId);
        query.addBindValue(jobId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot retain the adjusted measurement chain: %1").arg(query.lastError().text()));
        if (!insertPreparation(jobId, name, operatorName, replacementId))
            return false;
        query.prepare("UPDATE sessions SET state='cancelled' WHERE id=? AND state='preparing'");
        query.addBindValue(sessionId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot retain the replaced preparation: %1").arg(query.lastError().text()));
        return appendEvent(jobId, "acoustic-gain-adjusted",
                           {{"sessionId", sessionId}, {"sessionPointId", sessionPointId}, {"checkId", checkId},
                            {"replacementSessionId", replacementId}, {"oldSourceSnapshot", originalSource},
                            {"newSourceSnapshot", adjustedSource}, {"pascalsPerFullScale", appliedScale},
                            {"reason", "Explicit gain adjustment; original preparation retained; repeat pre-check required."}});
    });
    if (!saved) {
        if (adjusted) {
            const auto savedError = m_lastError;
            QString error;
            QJsonObject restored;
            if (!m_acousticGainAdjuster(sourceId, adjustedSource, originalSource.value("gain").toDouble(), restored, error) ||
                restored != originalSource)
                fail(tr("%1\nThe source gain could not be restored: %2. Inspect the source before continuing.")
                     .arg(savedError, error));
        }
        return {};
    }
    if (!reload())
        return {};
    for (const auto &value : m_sessions) {
        const auto session = value.toMap();
        if (session.value("id").toString() == replacementId)
            return session;
    }
    fail(tr("The replacement preparation could not be reloaded."));
    return {};
}

QVariantMap Workspace::inspectCapturedPreCheck(const QString &sessionPointId, const QString &directory)
{
    return inspectCapturedCheck(sessionPointId, directory, false);
}

QVariantMap Workspace::inspectCapturedPostCheck(const QString &sessionPointId, const QString &directory)
{
    return inspectCapturedCheck(sessionPointId, directory, true);
}

QVariantMap Workspace::inspectCapturedCheck(const QString &sessionPointId, const QString &directory, bool post)
{
    clearError();
    if (!m_ready) {
        fail(tr("The workspace is not ready."));
        return {};
    }
    if (directory.trimmed().isEmpty()) {
        fail(tr("Select a local capture archive directory."));
        return {};
    }
    QSqlQuery point(m_database);
    point.prepare("SELECT s.id,s.state,p.snapshot FROM session_points p "
                  "JOIN sessions s ON s.id=p.session_id WHERE p.id=?");
    point.addBindValue(sessionPointId);
    if (!point.exec()) {
        fail(tr("Cannot read the session measurement chain: %1").arg(point.lastError().text()));
        return {};
    }
    if (!point.next() || point.value(1).toString() != "preparing") {
        fail(tr("Captured checks require an existing measurement preparation."));
        return {};
    }
    const auto sessionId = QUuid(point.value(0).toString());
    QJsonObject recordedPoint;
    if (post) {
        QJsonObject recording;
        if (!readSessionEvent(point.value(0).toString(), "session-recording-imported", recording))
            return {};
        if (recording.isEmpty()) {
            fail(tr("Verify the stopped recording before documenting its post-check."));
            return {};
        }
        for (const auto &value : recording.value("points").toArray())
            if (value.toObject().value("id") == QJsonValue(sessionPointId))
                recordedPoint = value.toObject();
        if (recordedPoint.isEmpty()) {
            fail(tr("The post-check point is missing from the verified recording evidence."));
            return {};
        }
    } else if (!requireUnrecordedPreparation(point.value(0).toString())) {
        return {};
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(point.value(2).toString().toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        fail(tr("The session measurement-chain snapshot is damaged."));
        return {};
    }
    const auto snapshot = document.object();
    TimeSeriesChunk first;
    QString error;
    if (!TimeSeriesArchive::readChunk(QDir(directory).filePath("00000000000000000000.ofmts"), first, error)) {
        fail(tr("Cannot inspect captured check: %1").arg(error));
        return {};
    }
    if (first.format.sessionId != sessionId || first.format.sessionPointId != QUuid(sessionPointId)) {
        fail(tr("The archive belongs to a different measurement or session point."));
        return {};
    }
    if (post && first.format.pascalsPerFullScale != recordedPoint.value("pascalsPerFullScale").toDouble()) {
        fail(tr("A post-check must retain the recorded measurement's pressure factor."));
        return {};
    }
    const auto chain = snapshot.value("chain").toObject();
    if (!post && chain.contains("acousticCalibration") &&
        first.format.pascalsPerFullScale !=
            chain.value("acousticCalibration").toObject().value("pascalsPerFullScale").toDouble()) {
        fail(tr("A control pre-check must use the retained acoustic calibration pressure factor."));
        return {};
    }
    TimeSeriesArchive archive(directory, first.format);
    if (!archive.open()) {
        fail(archive.lastError());
        return {};
    }
    const auto start = archive.sourceStart();
    const auto check = archive.fieldCheck();
    const auto phase = post ? FieldCheckConfiguration::Phase::Post : FieldCheckConfiguration::Phase::Pre;
    if (!start || !check || check->configuration.phase != phase ||
        !start->fieldCheck || start->fieldCheck->phase != phase) {
        fail(tr("A finalized captured check with the requested pre/post phase is required."));
        return {};
    }
    if (start->sourceId != QUuid(snapshot.value("sourceId").toString()) ||
        start->sourceSnapshot != snapshot.value("chain").toObject().value("sourceSnapshot").toObject()) {
        fail(tr("The captured source configuration does not match this measurement's immutable chain."));
        return {};
    }
    const auto evidence = archive.fieldCheckEvidence();
    const auto bytes = QJsonDocument(evidence).toJson(QJsonDocument::Compact);
    QVariantMap preview{{"digest", QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())},
            {"evidence", evidence.toVariantMap()}, {"durationSeconds", check->energy.durationSeconds},
            {"inputComplete", archive.inputComplete()}, {"levelsAvailable", check->levelsAvailable},
            {"stabilityAvailable", check->stabilityAvailable},
            {"sourceId", start->sourceId.toString(QUuid::WithoutBraces)},
            {"sourceSnapshot", start->sourceSnapshot.toVariantMap()},
            {"sampleRate", first.format.sampleRate}, {"pascalsPerFullScale", first.format.pascalsPerFullScale}};
    if (!post && archive.inputComplete() && check->levelsAvailable && check->stabilityAvailable) {
        const auto scale = first.format.pascalsPerFullScale * std::pow(10.0, -check->deviationDb / 20.0);
        const auto gain = math::Calibration::gainDbFromPressureScale(scale);
        if (std::isfinite(gain) && gain >= -90 && gain <= 90)
            preview["suggestedGainDb"] = gain;
    }
    return preview;
}

bool Workspace::recordCapturedPreCheck(const QString &sessionPointId, const QString &directory,
                                      const QString &expectedDigest, const QVariantMap &documentation)
{
    return recordCapturedCheck(sessionPointId, directory, expectedDigest, documentation, false);
}

bool Workspace::recordCapturedPostCheck(const QString &sessionPointId, const QString &directory,
                                       const QString &expectedDigest, const QVariantMap &documentation)
{
    return recordCapturedCheck(sessionPointId, directory, expectedDigest, documentation, true);
}

bool Workspace::recordCapturedCheck(const QString &sessionPointId, const QString &directory,
                                   const QString &expectedDigest, const QVariantMap &documentation, bool post)
{
    clearError();
    for (const auto *key : {"operatorName", "calibrator", "evidenceReference"}) {
        if (documentation.value(key).toString().trimmed().isEmpty())
            return fail(tr("An operator, calibrator identification and protocol reference are required."));
    }
    if (documentation.value("confirmedForThisMeasurement").metaType().id() != QMetaType::Bool ||
        !documentation.value("confirmedForThisMeasurement").toBool())
        return fail(tr("Confirm that this acoustic check was performed for this individual measurement."));
    const auto observed = QDateTime::fromString(documentation.value("observedUtc").toString(), Qt::ISODateWithMs);
    if (!observed.isValid() || observed.timeSpec() == Qt::LocalTime)
        return fail(tr("The observation time must include a UTC offset."));
    const auto checkId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!transact([&]() {
        const auto inspected = inspectCapturedCheck(sessionPointId, directory, post);
        if (inspected.isEmpty())
            return false;
        if (expectedDigest.isEmpty() || inspected.value("digest").toString() != expectedDigest)
            return fail(tr("The captured observation changed. Inspect it again before confirming."));
        QSqlQuery point(m_database);
        point.prepare("SELECT s.id,s.job_id,s.created_utc,p.snapshot FROM session_points p "
                      "JOIN sessions s ON s.id=p.session_id WHERE p.id=?");
        point.addBindValue(sessionPointId);
        if (!point.exec() || !point.next())
            return fail(tr("Cannot read measurement preparation: %1").arg(point.lastError().text()));
        const auto sessionId = point.value(0).toString();
        const auto jobId = point.value(1).toString();
        const auto created = QDateTime::fromString(point.value(2).toString(), Qt::ISODateWithMs);
        const auto snapshot = QJsonDocument::fromJson(point.value(3).toString().toUtf8()).object();
        if (!created.isValid() || observed < created ||
            observed.msecsTo(QDateTime::currentDateTimeUtc()) / 1000.0 < inspected.value("durationSeconds").toDouble())
            return fail(tr("The entire documented check must be after this preparation and in the past."));
        if (post) {
            QJsonObject recording;
            if (!readSessionEvent(sessionId, "session-recording-imported", recording))
                return false;
            const auto ended = QDateTime::fromString(recording.value("endedUtc").toString(), Qt::ISODateWithMs);
            if (!ended.isValid() || observed < ended)
                return fail(tr("A post-check must start after the recorded measurement ended."));
        }
        if (documentation.value("calibrator").toString().trimmed() !=
            snapshot.value("chain").toObject().value("calibrator").toString().trimmed())
            return fail(tr("The observed calibrator does not match this session's documented chain."));
        point.finish();
        QSqlQuery duplicate(m_database);
        duplicate.prepare("SELECT observation FROM field_checks WHERE session_point_id=?");
        duplicate.addBindValue(sessionPointId);
        if (!duplicate.exec())
            return fail(tr("Cannot read earlier field checks: %1").arg(duplicate.lastError().text()));
        while (duplicate.next()) {
            QJsonParseError error;
            const auto priorDocument = QJsonDocument::fromJson(duplicate.value(0).toString().toUtf8(), &error);
            if (error.error != QJsonParseError::NoError || !priorDocument.isObject())
                return fail(tr("An earlier field-check observation is damaged."));
            const auto prior = priorDocument.object();
            if (prior.value("capturedDigest").toString() == expectedDigest)
                return fail(tr("This captured observation is already documented for this measurement."));
        }
        if (duplicate.lastError().isValid())
            return fail(tr("Cannot finish reading earlier field checks: %1").arg(duplicate.lastError().text()));
        QJsonObject record = QJsonObject::fromVariantMap(inspected);
        record.remove("digest");
        record.insert("kind", "captured-observation");
        record.insert("phase", post ? "post" : "pre");
        record.insert("capturedDigest", expectedDigest);
        record.insert("assessment", "unassessed");
        record.insert("observedUtc", observed.toUTC().toString(Qt::ISODateWithMs));
        for (const auto *key : {"operatorName", "calibrator", "evidenceReference"})
            record.insert(key, documentation.value(key).toString().trimmed());
        record.insert("timeProvenance", "operator-declared-not-native-clock");
        record.insert("confirmedForThisMeasurement", true);
        QSqlQuery insert(m_database);
        insert.prepare("INSERT INTO field_checks(id,session_point_id,recorded_utc,observation,supersedes_id,reason) "
                       "VALUES(?,?,?,?,NULL,'')");
        insert.addBindValue(checkId);
        insert.addBindValue(sessionPointId);
        insert.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        insert.addBindValue(QString::fromUtf8(QJsonDocument(record).toJson(QJsonDocument::Compact)));
        if (!insert.exec())
            return fail(tr("Cannot document captured check: %1").arg(insert.lastError().text()));
        return appendEvent(jobId, post ? "captured-post-check-documented" : "captured-pre-check-documented",
                           {{"sessionId", sessionId}, {"sessionPointId", sessionPointId},
                            {"checkId", checkId}, {"capturedDigest", expectedDigest}});
    }))
        return false;
    return reload();
}

} // namespace soundlevel
