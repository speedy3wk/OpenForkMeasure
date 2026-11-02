#include "workspace.h"
#include "storage/timeseriesarchive.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

namespace soundlevel {

QVariantMap Workspace::inspectCapturedPreCheck(const QString &sessionPointId, const QString &directory)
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
        fail(tr("Captured pre-checks require an existing measurement preparation."));
        return {};
    }
    const auto sessionId = QUuid(point.value(0).toString());
    if (!requireUnrecordedPreparation(point.value(0).toString()))
        return {};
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
        fail(tr("Cannot inspect captured pre-check: %1").arg(error));
        return {};
    }
    if (first.format.sessionId != sessionId || first.format.sessionPointId != QUuid(sessionPointId)) {
        fail(tr("The archive belongs to a different measurement or session point."));
        return {};
    }
    TimeSeriesArchive archive(directory, first.format);
    if (!archive.open()) {
        fail(archive.lastError());
        return {};
    }
    const auto start = archive.sourceStart();
    const auto check = archive.fieldCheck();
    if (!start || !check || check->configuration.phase != FieldCheckConfiguration::Phase::Pre ||
        !start->fieldCheck || start->fieldCheck->phase != FieldCheckConfiguration::Phase::Pre) {
        fail(tr("A finalized captured pre-check with a persisted pre-check request is required."));
        return {};
    }
    if (start->sourceId != QUuid(snapshot.value("sourceId").toString()) ||
        start->sourceSnapshot != snapshot.value("chain").toObject().value("sourceSnapshot").toObject()) {
        fail(tr("The captured source configuration does not match this measurement's immutable chain."));
        return {};
    }
    const auto evidence = archive.fieldCheckEvidence();
    const auto bytes = QJsonDocument(evidence).toJson(QJsonDocument::Compact);
    return {{"digest", QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())},
            {"evidence", evidence.toVariantMap()}, {"durationSeconds", check->energy.durationSeconds},
            {"inputComplete", archive.inputComplete()}, {"levelsAvailable", check->levelsAvailable},
            {"stabilityAvailable", check->stabilityAvailable},
            {"sourceId", start->sourceId.toString(QUuid::WithoutBraces)},
            {"sourceSnapshot", start->sourceSnapshot.toVariantMap()},
            {"sampleRate", first.format.sampleRate}, {"pascalsPerFullScale", first.format.pascalsPerFullScale}};
}

bool Workspace::recordCapturedPreCheck(const QString &sessionPointId, const QString &directory,
                                      const QString &expectedDigest, const QVariantMap &documentation)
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
        const auto inspected = inspectCapturedPreCheck(sessionPointId, directory);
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
        record.insert("phase", "pre");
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
            return fail(tr("Cannot document captured pre-check: %1").arg(insert.lastError().text()));
        return appendEvent(jobId, "captured-pre-check-documented",
                           {{"sessionId", sessionId}, {"sessionPointId", sessionPointId},
                            {"checkId", checkId}, {"capturedDigest", expectedDigest}});
    }))
        return false;
    return reload();
}

} // namespace soundlevel
