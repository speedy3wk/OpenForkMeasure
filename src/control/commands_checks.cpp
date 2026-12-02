#include "control/commands.h"

#include "audio/client.h"
#include "generator.h"
#include "remote/item.h"
#include "source/equalizer.h"
#include "source/filtersource.h"
#include "source/group.h"
#include "source/inputsource.h"
#include "source/sourcelist.h"
#include "source/sourcewindowing.h"
#include "source/standardline.h"
#include "source/stored.h"
#include "source/union.h"
#include "worker/workerclient.h"
#include "workspace/workspace.h"

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <utility>

namespace control
{
namespace
{

QString argString(const QJsonObject& arguments, const char* key)
{
    return arguments.value(QLatin1String(key)).toString();
}

bool confirmed(const QJsonObject& arguments)
{
    return arguments.value("confirmed") == QJsonValue(true);
}

bool integerIn(const QJsonValue& value, qsizetype low, qsizetype high)
{
    return value.isDouble() && value.toDouble() == double(value.toInt()) && value.toInt() >= low &&
           value.toInt() <= high;
}

bool realIn(const QJsonValue& value, double low, double high)
{
    return value.isDouble() && std::isfinite(value.toDouble()) && value.toDouble() >= low && value.toDouble() <= high;
}


} // namespace

CommandResult Commands::startCheckRecording(const QVariantMap& request,
                                                              const QString& measurementPointId,
                                                              const QString& phase)
{
    const auto checkId = request.value("measurementId").toString();
    if (!m_worker->startRecording(request))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    m_acousticChecks.insert(checkId, {{"measurementPointId", measurementPointId}, {"phase", phase}});
    m_worker->observeRecording(checkId, QStringLiteral("host-commands"));
    emit checkRecordingsChanged();
    return commandPending(QJsonObject{{"captureId", checkId}});
}

void Commands::forgetCheck(const QString& checkId)
{
    if (!m_acousticChecks.remove(checkId))
        return;
    if (m_worker)
        m_worker->releaseRecording(checkId, QStringLiteral("host-commands"));
    emit checkRecordingsChanged();
}

void Commands::releaseStoppedChecks(const QString& measurementPointId, const QString& phase,
                                        const QString& keepId)
{
    for (auto it = m_acousticChecks.begin(); it != m_acousticChecks.end();) {
        const auto recording = m_worker->recordingFor(it.key());
        if (it.key() != keepId && it.value().value("measurementPointId").toString() == measurementPointId &&
            it.value().value("phase").toString() == phase && recording.fresh &&
            (recording.state == "stopped" || recording.state == "failed")) {
            const auto id = it.key();
            it = m_acousticChecks.erase(it);
            m_worker->releaseRecording(id, QStringLiteral("host-commands"));
            emit checkRecordingsChanged();
        } else {
            ++it;
        }
    }
}

CommandResult Commands::commandCaptureCheck(const QJsonObject& arguments)
{
    const auto measurementPointId = argString(arguments, "measurementPointId");
    const auto phase = argString(arguments, "phase");
    releaseStoppedChecks(measurementPointId, phase);
    if (!confirmed(arguments) || m_worker->connectionState() != "ready")
        return commandFailed(tr("An explicit confirmation and a ready worker are required."));
    if (m_acousticChecks.size() >= 8)
        return commandFailed(tr("Too many pending acoustic checks."));
    const auto duration = arguments.value("durationSeconds");
    bool alreadyRequested = false;
    for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it)
        alreadyRequested |= it.value().value("measurementPointId").toString() == measurementPointId &&
                            it.value().value("phase").toString() == phase;
    if (alreadyRequested)
        return commandFailed(tr("A check for this point and phase is already pending."));
    if (!arguments.value("referenceDb").isDouble() || !arguments.value("frequencyHz").isDouble() ||
        !duration.isDouble() || duration.toDouble() != double(duration.toInt()))
        return commandFailed(tr("Invalid acoustic check parameters."));
    const auto request = m_workspace->prepareAcousticCheck(measurementPointId, phase,
                                                           arguments.value("referenceDb").toDouble(),
                                                           arguments.value("frequencyHz").toDouble(),
                                                           duration.toInt());
    if (request.isEmpty())
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    return startCheckRecording(request, measurementPointId, phase);
}

QString Commands::latestCheckId(const QString& measurementPointId) const
{
    QString documentedCheck;
    for (const auto& measurement : m_workspace->measurements())
        for (const auto& point : measurement.toMap().value("points").toList()) {
            const auto prepared = point.toMap();
            if (prepared.value("id").toString() == measurementPointId) {
                const auto checks = prepared.value("checks").toList();
                if (!checks.isEmpty())
                    documentedCheck = checks.last().toMap().value("id").toString();
            }
        }
    return documentedCheck;
}

CommandResult Commands::recordCapturedCheck(const QJsonObject& arguments, const QString& checkId,
                                                              const QString& directory, bool post)
{
    const auto measurementPointId = argString(arguments, "measurementPointId");
    if (!m_workspace->recordGuidedCheck(measurementPointId, directory, argString(arguments, "expectedDigest"),
                                       post))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    const auto documentedCheck = latestCheckId(measurementPointId);
    if (documentedCheck.isEmpty())
        return commandFailed(tr("The documented calibration check could not be reloaded."));
    CommandResult result;
    if (arguments.value("applyGain") == QJsonValue(true)) {
        const auto gain =
            m_workspace->applyCapturedGain(measurementPointId, documentedCheck, true);
        if (gain.isEmpty())
            return commandFailed(commandError(tr("The measured gain could not be applied.")));
        result = commandCompleted(QJsonObject::fromVariantMap(gain));
    } else {
        result = commandCompleted(QJsonObject{{"checkId", documentedCheck}});
    }
    forgetCheck(checkId);
    return result;
}

CommandResult Commands::commandCapturedCheck(const QString& operation,
                                                               const QJsonObject& arguments)
{
    const auto checkId = argString(arguments, "captureId");
    const auto check = m_acousticChecks.value(checkId);
    const auto recording = m_worker->recordingFor(checkId);
    if (check.isEmpty() || check.value("measurementPointId").toString() != argString(arguments, "measurementPointId") ||
        !recording.fresh || recording.measurementId != checkId || recording.state != "stopped" ||
        recording.directory.isEmpty())
        return commandFailed(tr("A fresh, completed check for the targeted point is required."));
    const auto measurementPointId = argString(arguments, "measurementPointId");
    const auto directory = QDir(recording.directory).filePath(measurementPointId);
    const auto post = check.value("phase").toString() == "post";
    if (operation == "inspectCapturedCheck") {
        const auto result = m_workspace->inspectGuidedCheck(measurementPointId, directory, post);
        return result.isEmpty() ? commandFailed(commandError(tr("The measurement action could not be completed.")))
                                : commandCompleted(QJsonObject::fromVariantMap(result));
    }
    return recordCapturedCheck(arguments, checkId, directory, post);
}

CommandResult Commands::commandCaptureLocation(const QJsonObject& arguments)
{
    const auto measurementPointId = argString(arguments, "measurementPointId");
    releaseStoppedChecks(measurementPointId, "location", argString(arguments, "baselineId"));
    if (m_worker->connectionState() != "ready" || m_acousticChecks.size() >= 8 ||
        !arguments.value("durationSeconds").isDouble() ||
        arguments.value("durationSeconds").toDouble() != arguments.value("durationSeconds").toInt())
        return commandFailed(tr("A ready worker and a valid comparison duration are required."));
    const auto request = m_workspace->prepareLocationCheck(
        measurementPointId, argString(arguments, "position"), argString(arguments, "locationName"),
        arguments.value("durationSeconds").toInt(), arguments.value("signalSettings").toObject().toVariantMap(),
        argString(arguments, "baselineId"));
    if (request.isEmpty())
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    return startCheckRecording(request, measurementPointId, "location");
}

bool Commands::locationCapturesReady(const QStringList& captureIds, const QString& measurementPointId) const
{
    bool valid = true;
    for (const auto& id : captureIds) {
        const auto check = m_acousticChecks.value(id);
        const auto recording = m_worker->recordingFor(id);
        valid &= check.value("measurementPointId").toString() == measurementPointId &&
                 check.value("phase").toString() == "location" && recording.fresh && recording.state == "stopped";
    }
    return valid;
}

CommandResult Commands::commandLocationCheck(const QString& operation,
                                                               const QJsonObject& arguments)
{
    const auto measurementPointId = argString(arguments, "measurementPointId");
    const auto ids = operation == "inspectLocation"
                         ? QStringList{argString(arguments, "captureId")}
                         : QStringList{argString(arguments, "baselineId"), argString(arguments, "targetId")};
    if (!locationCapturesReady(ids, measurementPointId))
        return commandFailed(tr("Completed, verified location captures for this measurement are required."));
    const auto result =
        operation == "inspectLocation"
            ? m_workspace->inspectLocationCheck(measurementPointId, argString(arguments, "captureId"))
            : m_workspace->applyCapturedLocation(measurementPointId, argString(arguments, "baselineId"),
                                                 argString(arguments, "targetId"), confirmed(arguments));
    if (result.isEmpty())
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    if (operation == "applyLocation")
        for (const auto& id : ids)
            forgetCheck(id);
    return commandCompleted(QJsonObject::fromVariantMap(result));
}


} // namespace control
