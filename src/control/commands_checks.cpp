#include "control/commands.h"

#include "worker/workerclient.h"
#include "workspace/workspace.h"

#include <QDir>
#include <QUuid>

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

bool terminalCheckState(const QString& state)
{
    return state == QLatin1String("stopped") || state == QLatin1String("incomplete") ||
           state == QLatin1String("failed") || state == QLatin1String("interrupted");
}

bool unusableCheckState(const QString& state)
{
    return state == QLatin1String("incomplete") || state == QLatin1String("failed") ||
           state == QLatin1String("interrupted");
}

} // namespace

CommandResult Commands::startCheckCapture(const QJsonObject& arguments, CheckCaptureKind kind, const QString& subjectId,
                                          const QString& phase, const QString& keepId,
                                          const std::function<QJsonObject()>& prepare)
{
    const auto duration = arguments.value("durationSeconds");
    if (!confirmed(arguments) || m_worker->connectionState() != "ready")
        return commandFailed(tr("An explicit confirmation and a ready worker are required."));
    if (subjectId.isEmpty() || !duration.isDouble() || duration.toDouble() != double(duration.toInt()))
        return commandFailed(tr("A check capture needs a target and a whole-second duration."));
    releaseCompletedCheckCaptures(subjectId, kind, phase, keepId);
    if (m_checkCaptures.size() >= 8)
        return commandFailed(tr("Too many pending check captures."));
    for (auto it = m_checkCaptures.cbegin(); it != m_checkCaptures.cend(); ++it) {
        if (it.key() != keepId && it->subjectId == subjectId && it->kind == kind && it->phase == phase)
            return commandFailed(tr("A check capture for this item and phase is already pending."));
    }

    const auto request = prepare();
    if (request.isEmpty())
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    const auto captureId = request.value("measurementId").toString();
    if (QUuid(captureId).isNull())
        return commandFailed(tr("The check capture request has no valid identifier."));
    if (!m_worker->observeRecording(captureId, QStringLiteral("host-check-captures")))
        return commandFailed(commandError(tr("The check capture could not be observed.")));

    m_checkCaptures.insert(captureId, {subjectId, kind, phase, false});
    if (!m_worker->startRecording(request)) {
        forgetCheck(captureId);
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    }
    return commandPending(QJsonObject{{"captureId", captureId}});
}

void Commands::releaseTerminalCheckCaptures()
{
    if (!m_worker)
        return;
    const bool ready = m_worker->connectionState() == QLatin1String("ready");
    const auto status = m_worker->statusSnapshot();
    const bool freshStatus = m_worker->statusFresh();
    for (auto it = m_checkCaptures.begin(); it != m_checkCaptures.end();) {
        const auto recording = m_worker->recordingFor(it.key());
        const bool fresh = ready && recording.fresh;
        const bool failed = fresh && unusableCheckState(recording.state);
        const bool released = fresh && it->releaseRequested && terminalCheckState(recording.state);
        const bool absent = it->releaseRequested && freshStatus && !status.measurementIds.contains(it.key());
        if (failed || released || absent) {
            const auto captureId = it.key();
            it = m_checkCaptures.erase(it);
            m_worker->releaseRecording(captureId, QStringLiteral("host-check-captures"));
        } else {
            ++it;
        }
    }
}

void Commands::forgetCheck(const QString& captureId)
{
    if (!m_checkCaptures.remove(captureId))
        return;
    if (m_worker)
        m_worker->releaseRecording(captureId, QStringLiteral("host-check-captures"));
}

void Commands::releaseCompletedCheckCaptures(const QString& subjectId, CheckCaptureKind kind, const QString& phase,
                                             const QString& keepId)
{
    releaseTerminalCheckCaptures();
    for (auto it = m_checkCaptures.begin(); it != m_checkCaptures.end();) {
        const auto recording = m_worker->recordingFor(it.key());
        if (it.key() != keepId && it->subjectId == subjectId && it->kind == kind && it->phase == phase &&
            recording.fresh && recording.state == QLatin1String("stopped")) {
            const auto captureId = it.key();
            it = m_checkCaptures.erase(it);
            m_worker->releaseRecording(captureId, QStringLiteral("host-check-captures"));
        } else {
            ++it;
        }
    }
}

bool Commands::completedCheckCapture(const QString& captureId, CheckCaptureKind kind, const QString& subjectId,
                                     workspace::Recording& recording) const
{
    const auto active = m_checkCaptures.value(captureId);
    recording = m_worker->recordingFor(captureId);
    return !active.releaseRequested && active.kind == kind && active.subjectId == subjectId &&
           !active.phase.isEmpty() && m_worker->connectionState() == "ready" && recording.fresh &&
           recording.measurementId == captureId && recording.state == "stopped" && !recording.directory.isEmpty();
}

CommandResult Commands::commandReleaseCheckCapture(const QJsonObject& arguments)
{
    const auto captureId = argString(arguments, "captureId");
    if (QUuid(captureId).isNull())
        return commandFailed(tr("A valid check capture identifier is required."));
    auto active = m_checkCaptures.find(captureId);
    if (active == m_checkCaptures.end())
        return commandCompleted();
    active->releaseRequested = true;
    releaseTerminalCheckCaptures();
    return commandCompleted();
}

CommandResult Commands::commandCaptureCheck(const QJsonObject& arguments)
{
    const auto measurementPointId = argString(arguments, "measurementPointId");
    const auto phase = argString(arguments, "phase");
    if (!arguments.value("referenceDb").isDouble() || !arguments.value("frequencyHz").isDouble())
        return commandFailed(tr("Invalid acoustic check parameters."));
    return startCheckCapture(arguments, CheckCaptureKind::Acoustic, measurementPointId, phase, {},
                             [this, &arguments, &measurementPointId, &phase]() {
                                 return m_workspace->prepareAcousticCheck(measurementPointId, phase,
                                                                          arguments.value("referenceDb").toDouble(),
                                                                          arguments.value("frequencyHz").toDouble(),
                                                                          arguments.value("durationSeconds").toInt());
                             });
}

CommandResult Commands::commandStartSourceAcousticCheck(const QJsonObject& arguments)
{
    const auto sourceId = argString(arguments, "sourceId");
    if (!arguments.value("referenceDb").isDouble() || !arguments.value("frequencyHz").isDouble())
        return commandFailed(tr("Invalid acoustic check parameters."));
    return startCheckCapture(arguments, CheckCaptureKind::SourceAcoustic, sourceId, QStringLiteral("pre"), {},
                             [this, &arguments, &sourceId]() {
                                 return m_workspace->prepareSourceAcousticCheck(
                                     sourceId, arguments.value("referenceDb").toDouble(),
                                     arguments.value("frequencyHz").toDouble(),
                                     arguments.value("durationSeconds").toInt());
                             });
}

QString Commands::latestCheckId(const QString& measurementPointId) const
{
    QString documentedCheck;
    for (const auto* measurement : m_workspace->measurements())
        for (const auto& point : measurement->data().points)
            if (point.id == measurementPointId && !point.checks.isEmpty())
                documentedCheck = point.checks.constLast().id;
    return documentedCheck;
}

CommandResult Commands::commandCapturedCheck(const QString& operation, const QJsonObject& arguments)
{
    const auto captureId = argString(arguments, "captureId");
    const auto measurementPointId = argString(arguments, "measurementPointId");
    workspace::Recording recording;
    if (!completedCheckCapture(captureId, CheckCaptureKind::Acoustic, measurementPointId, recording))
        return commandFailed(tr("A fresh, completed check capture for this measurement point is required."));

    const auto active = m_checkCaptures.value(captureId);
    const auto directory = QDir(recording.directory).filePath(measurementPointId);
    if (operation == "inspectCapturedCheck") {
        const auto result =
            m_workspace->inspectGuidedCheck(measurementPointId, directory, active.phase == QLatin1String("post"));
        return result.isEmpty() ? commandFailed(commandError(tr("The measurement action could not be completed.")))
                                : commandCompleted(result);
    }
    if (!m_workspace->recordGuidedCheck(measurementPointId, directory, argString(arguments, "expectedDigest"),
                                        active.phase == QLatin1String("post")))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    const auto documentedCheck = latestCheckId(measurementPointId);
    if (documentedCheck.isEmpty())
        return commandFailed(tr("The documented calibration check could not be reloaded."));
    if (arguments.value("applyGain") == QJsonValue(true)) {
        const auto measurement = m_workspace->applyCapturedGain(measurementPointId, documentedCheck, true);
        if (measurement.isEmpty())
            return commandFailed(commandError(tr("The measured gain could not be applied.")));
        forgetCheck(captureId);
        return commandCompleted(measurement);
    }
    forgetCheck(captureId);
    return commandCompleted(QJsonObject{{"checkId", documentedCheck}});
}

CommandResult Commands::commandCaptureLocation(const QJsonObject& arguments)
{
    const auto measurementPointId = argString(arguments, "measurementPointId");
    const auto baselineId = argString(arguments, "baselineId");
    return startCheckCapture(arguments, CheckCaptureKind::Location, measurementPointId, QStringLiteral("location"),
                             baselineId, [this, &arguments, &measurementPointId, &baselineId]() {
                                 return m_workspace->prepareLocationCheck(
                                     measurementPointId, argString(arguments, "position"),
                                     argString(arguments, "locationName"), arguments.value("durationSeconds").toInt(),
                                     arguments.value("signalSettings").toObject(), baselineId);
                             });
}

CommandResult Commands::commandLocationCheck(const QString& operation, const QJsonObject& arguments)
{
    const auto measurementPointId = argString(arguments, "measurementPointId");
    const QStringList captureIds = operation == "inspectLocation" ? QStringList{argString(arguments, "captureId")}
                                                                  : QStringList{argString(arguments, "baselineId"),
                                                                                argString(arguments, "targetId")};
    if (captureIds.isEmpty() || (captureIds.size() == 2 && captureIds.at(0) == captureIds.at(1)))
        return commandFailed(tr("Distinct location captures for this measurement are required."));
    for (const auto& captureId : captureIds) {
        workspace::Recording recording;
        if (!completedCheckCapture(captureId, CheckCaptureKind::Location, measurementPointId, recording))
            return commandFailed(tr("Fresh, completed location captures for this measurement are required."));
    }

    const auto result =
        operation == "inspectLocation"
            ? m_workspace->inspectLocationCheck(measurementPointId, argString(arguments, "captureId"))
            : m_workspace->applyCapturedLocation(measurementPointId, argString(arguments, "baselineId"),
                                                 argString(arguments, "targetId"), confirmed(arguments));
    if (result.isEmpty())
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    if (operation == "applyLocation")
        for (const auto& captureId : captureIds)
            forgetCheck(captureId);
    return commandCompleted(result);
}

CommandResult Commands::commandSourceAcousticCheck(const QString& operation, const QJsonObject& arguments)
{
    const auto sourceId = argString(arguments, "sourceId");
    const auto captureId = argString(arguments, "captureId");
    workspace::Recording recording;
    if (!completedCheckCapture(captureId, CheckCaptureKind::SourceAcoustic, sourceId, recording))
        return commandFailed(tr("A fresh, completed source calibration capture is required."));

    if (operation == "inspectSourceAcousticCheck") {
        const auto result = m_workspace->inspectSourceAcousticCheck(sourceId, captureId);
        return result.isEmpty() ? commandFailed(commandError(tr("The measurement action could not be completed.")))
                                : commandCompleted(result);
    }
    const auto success =
        operation == "applySourceAcousticGain"
            ? m_workspace->applySourceAcousticGain(sourceId, captureId, argString(arguments, "expectedDigest"),
                                                   confirmed(arguments))
            : m_workspace->confirmSourceCalibration(sourceId, captureId, argString(arguments, "expectedDigest"));
    if (!success)
        return commandFailed(commandError(tr("The source calibration could not be saved.")));
    forgetCheck(captureId);
    return commandCompleted();
}

} // namespace control
