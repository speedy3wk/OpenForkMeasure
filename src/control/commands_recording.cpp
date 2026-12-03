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

} // namespace

void Commands::syncRecordingObservations()
{
    if (!m_workspace || !m_workspace->ready() || !m_worker)
        return;

    QSet<QString> wanted;
    for (const auto* measurement : m_workspace->measurements())
        if (measurement->stateValue() == MeasurementState::RecordingRequested &&
            !m_recordingsAwaitingStart.contains(measurement->id()))
            wanted.insert(measurement->id());

    for (const auto& measurementId : std::as_const(m_observedRecordings)) {
        if (wanted.contains(measurementId))
            continue;
        m_worker->releaseRecording(measurementId, QStringLiteral("commands-recording-verification"));
        m_automaticImportAttempts.remove(measurementId);
    }
    m_observedRecordings.intersect(wanted);

    for (const auto& measurementId : std::as_const(wanted)) {
        if (!m_observedRecordings.contains(measurementId)) {
            m_observedRecordings.insert(measurementId);
            if (!m_worker->observeRecording(measurementId, QStringLiteral("commands-recording-verification"))) {
                m_observedRecordings.remove(measurementId);
                continue;
            }
        }
        const auto recording = reviewableRecording(measurementId);
        const auto attempted = m_automaticImportAttempts.constFind(measurementId);
        if (recording && (attempted == m_automaticImportAttempts.cend() || *attempted != recording->directory))
            beginRecordingImport(measurementId, *recording);
    }
}

CommandResult Commands::commandPrepareRecording(const QJsonObject& arguments)
{
    const auto enabled = arguments.value("eventAudioEnabled");
    const auto budget = arguments.value("eventAudioBudgetBytes");
    const bool invalidBudget = arguments.contains("eventAudioBudgetBytes") &&
                               (!budget.isDouble() || !std::isfinite(budget.toDouble()) ||
                                std::floor(budget.toDouble()) != budget.toDouble() || budget.toDouble() < 48 ||
                                budget.toDouble() > 9007199254740991.0);
    if ((arguments.contains("eventAudioEnabled") && !enabled.isBool()) || invalidBudget ||
        (enabled == QJsonValue(true) && !arguments.contains("eventAudioBudgetBytes")))
        return commandFailed(tr("Invalid event-audio recording options."));
    const auto measurementId = argString(arguments, "measurementId");
    const auto* measurement = m_workspace->measurement(measurementId);
    const bool preparing = measurement && measurement->stateValue() == MeasurementState::Preparing;
    // Freezing the request publishes the new state before the start command can be queued.
    if (preparing)
        m_recordingsAwaitingStart.insert(measurementId);
    const auto result = m_workspace->prepareRecording(
        measurementId, arguments.value("confirmedUnvalidated") == QJsonValue(true), enabled == QJsonValue(true),
        budget.isDouble() ? qint64(budget.toDouble()) : 1073741824LL);
    if (preparing && result.isEmpty())
        m_recordingsAwaitingStart.remove(measurementId);
    return result.isEmpty() ? commandFailed(commandError(tr("The recording could not be prepared.")))
                            : commandCompleted(result);
}

CommandResult Commands::commandStartRecording(const QJsonObject& arguments)
{
    QJsonObject request;
    const auto measurementId = argString(arguments, "measurementId");
    if (!confirmed(arguments))
        return commandFailed(tr("Starting a recording requires explicit confirmation."));
    if (arguments.contains("request"))
        return commandFailed(tr("The supplied recording request is invalid."));
    if (m_worker->connectionState() != "ready")
        return commandFailed(tr("The measurement worker is not ready."));
    if (!m_workspace->validateRecordingRequest(measurementId, request))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    if (!m_worker->startRecording(request))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    m_recordingsAwaitingStart.remove(measurementId);
    syncRecordingObservations();
    return commandPending();
}

CommandResult Commands::commandStopRecording(const QJsonObject& arguments)
{
    const auto measurementId = argString(arguments, "measurementId");
    const auto recording = m_worker->recordingFor(measurementId);
    if (!confirmed(arguments))
        return commandFailed(tr("Stopping a recording requires explicit confirmation."));
    if (m_worker->connectionState() != "ready" || QUuid(measurementId).isNull() || !recording.fresh ||
        recording.measurementId != measurementId || recording.state != "recording")
        return commandFailed(tr("A fresh recording status for the targeted measurement is required."));
    if (!m_worker->stopRecording(measurementId))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    return commandPending();
}

CommandResult Commands::commandImportRecordedMeasurement(const QJsonObject& arguments)
{
    const auto measurementId = argString(arguments, "measurementId");
    if (arguments.contains("directory") || QUuid(measurementId).isNull())
        return commandFailed(
            tr("A valid measurement ID is required; the recording directory is selected by the host."));
    const auto* measurement = m_workspace->measurement(measurementId);
    if (!measurement)
        return commandFailed(tr("This Measurement is no longer available."));
    if (measurement->stateValue() == MeasurementState::Recorded)
        return commandCompleted();
    if (measurement->stateValue() != MeasurementState::RecordingRequested)
        return commandFailed(tr("This Measurement has no pending Recording to verify."));

    const auto recording = reviewableRecording(measurementId);
    return recording ? beginRecordingImport(measurementId, *recording)
                     : commandFailed(tr("A fresh, ended server recording is required."));
}

std::optional<workspace::Recording> Commands::reviewableRecording(const QString& measurementId) const
{
    if (m_worker->connectionState() != QLatin1String("ready"))
        return std::nullopt;
    auto recording = m_worker->recordingFor(measurementId);
    if (!recording.fresh || recording.measurementId != measurementId ||
        !workspace::Recording::isReviewable(recording.stateValue()))
        return std::nullopt;
    return recording;
}

CommandResult Commands::beginRecordingImport(const QString& measurementId, const workspace::Recording& recording)
{
    m_automaticImportAttempts.insert(measurementId, recording.directory);
    if (!m_workspace->importRecordedMeasurementAsync(measurementId, recording.directory)) {
        const auto error = m_workspace->lastError();
        return commandFailed(error.isEmpty() ? tr("The recording archive could not be verified.") : error);
    }
    return commandPending();
}

CommandResult Commands::commandSetLocationEnabled(const QJsonObject& arguments)
{
    if (!arguments.value("enabled").isBool())
        return commandFailed(tr("Select whether to enable the measured correction."));
    const auto result = m_workspace->setLocationEnabled(argString(arguments, "measurementPointId"),
                                                        arguments.value("enabled").toBool());
    return result.isEmpty() ? commandFailed(commandError(tr("The measurement action could not be completed.")))
                            : commandCompleted(result);
}


} // namespace control
