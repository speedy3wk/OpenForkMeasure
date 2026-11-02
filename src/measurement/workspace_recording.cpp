#include "workspace.h"
#include "worker/inputprotocol.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QSqlError>
#include <cmath>

namespace soundlevel {

void Workspace::setRecordingSourceResolver(const RecordingSourceResolver &resolver)
{
    m_recordingSourceResolver = resolver;
}

bool Workspace::readRecordingRequest(const QString &sessionId, QJsonObject &request)
{
    request = {};
    QSqlQuery query(m_database);
    query.prepare("SELECT payload FROM events WHERE kind='session-recording-requested' "
                  "AND job_id=(SELECT job_id FROM sessions WHERE id=?) ORDER BY sequence");
    query.addBindValue(sessionId);
    if (!query.exec())
        return fail(tr("Cannot read the recording request journal: %1").arg(query.lastError().text()));
    while (query.next()) {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(query.value(0).toString().toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            return fail(tr("The recording request journal is damaged."));
        if (document.object().value("sessionId") == QJsonValue(sessionId)) {
            if (!request.isEmpty())
                return fail(tr("The session has duplicate recording requests."));
            request = document.object();
        }
    }
    if (query.lastError().isValid())
        return fail(tr("Cannot finish reading the recording request: %1").arg(query.lastError().text()));
    return true;
}

bool Workspace::requireUnrecordedPreparation(const QString &sessionId)
{
    QJsonObject request;
    return readRecordingRequest(sessionId, request) &&
           (request.isEmpty() || fail(tr("Recording was requested for this preparation; its original pre-check history is now frozen.")));
}

QVariantMap Workspace::recordingRequest(const QString &sessionId)
{
    clearError();
    QJsonObject request;
    if (!m_ready || !readRecordingRequest(sessionId, request)) {
        if (!m_ready)
            fail(tr("The workspace is not ready."));
        return {};
    }
    if (request.isEmpty())
        fail(tr("This measurement has no recording request."));
    return request.toVariantMap();
}

QVariantMap Workspace::prepareRecording(const QString &sessionId, const QVariantMap &pressureScales,
                                       bool confirmedUnvalidated)
{
    clearError();
    if (!m_ready || !m_recordingSourceResolver || !confirmedUnvalidated) {
        fail(tr("Initialize the workspace, connect existing OSM sources and explicitly confirm unvalidated recording."));
        return {};
    }
    QJsonObject request;
    if (!transact([&]() {
        QVariantList sessions;
        if (!loadSessions(sessions, sessionId))
            return false;
        if (sessionId.isEmpty() || sessions.size() != 1 ||
            sessions.first().toMap().value("state").toString() != "preparing")
            return fail(tr("Select an unused individual measurement preparation."));
        const auto session = sessions.first().toMap();
        const auto points = session.value("points").toList();
        if (points.isEmpty() || points.size() > 8 || pressureScales.size() != points.size())
            return fail(tr("Supply a Pa/full-scale factor for every point (one to eight points)."));
        QJsonArray bindings;
        for (const auto &value : points) {
            const auto point = value.toMap();
            const auto id = point.value("id").toString();
            const auto scaleValue = pressureScales.value(id);
            bool ok = false;
            const auto scale = scaleValue.toDouble(&ok);
            if (scaleValue.metaType().id() == QMetaType::Bool || scaleValue.metaType().id() == QMetaType::QString ||
                !ok || !std::isfinite(scale) || scale <= 0)
                return fail(tr("Every pressure factor must be a finite positive number in Pa/full scale; gain is not a substitute."));
            const auto snapshot = QJsonObject::fromVariantMap(point.value("snapshot").toMap());
            QJsonObject binding;
            QString error;
            if (!m_recordingSourceResolver(snapshot.value("sourceId").toString(),
                    snapshot.value("chain").toObject().value("sourceSnapshot").toObject(), binding, error))
                return fail(tr("The prepared OSM source cannot be bound: %1").arg(error));
            binding["id"] = id;
            binding["sourceId"] = snapshot.value("sourceId");
            binding["sourceSnapshot"] = snapshot.value("chain").toObject().value("sourceSnapshot");
            binding["pascalsPerFullScale"] = scale;
            bindings.append(binding);
        }
        request = {{"sessionId", sessionId}, {"jobId", session.value("jobId").toString()},
                   {"operatorName", session.value("operatorName").toString()}, {"confirmedUnvalidated", true},
                   {"points", bindings}, {"preparation", QJsonObject::fromVariantMap(session)}};
        // The entire authenticated envelope, not just point data, must fit the transport.
        if (QJsonDocument(QJsonObject{{"protocol", 1}, {"id", QString(20, '9')},
                {"method", "session-start"}, {"session", request}}).toJson(QJsonDocument::Compact).size() + 1 >
                    inputprotocol::MaximumControlBytes)
            return fail(tr("The preparation is too large for the current worker session request limit."));
        return appendEvent(session.value("jobId").toString(), "session-recording-requested", request);
    }))
        return {};
    if (!reload())
        return {};
    return request.toVariantMap();
}

} // namespace soundlevel
