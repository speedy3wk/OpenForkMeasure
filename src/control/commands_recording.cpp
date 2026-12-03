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

CommandResult Commands::commandPrepareRecording(const QJsonObject& arguments)
{
    const auto enabled = arguments.value("eventAudioEnabled");
    const auto budget = arguments.value("eventAudioBudgetBytes");
    const bool invalidBudget =
        arguments.contains("eventAudioBudgetBytes") &&
        (!budget.isDouble() || !std::isfinite(budget.toDouble()) || std::floor(budget.toDouble()) != budget.toDouble() ||
         budget.toDouble() < 48 || budget.toDouble() > 9007199254740991.0);
    if ((arguments.contains("eventAudioEnabled") && !enabled.isBool()) || invalidBudget ||
        (enabled == QJsonValue(true) && !arguments.contains("eventAudioBudgetBytes")))
        return commandFailed(tr("Invalid event-audio recording options."));
    const auto result =
        m_workspace->prepareRecording(argString(arguments, "measurementId"),
                                       arguments.value("confirmedUnvalidated") == QJsonValue(true),
                                       enabled == QJsonValue(true),
                                       budget.isDouble() ? qint64(budget.toDouble()) : 1073741824LL);
    return result.isEmpty() ? commandFailed(commandError(tr("The recording could not be prepared.")))
                            : commandCompleted(QJsonObject::fromVariantMap(result));
}

CommandResult Commands::commandStartRecording(const QJsonObject& arguments, Origin origin)
{
    QVariantMap request;
    const auto measurementId = argString(arguments, "measurementId");
    if (!confirmed(arguments))
        return commandFailed(tr("Starting a recording requires explicit confirmation."));
    if (m_worker->connectionState() != "ready")
        return commandFailed(tr("The measurement worker is not ready."));
    const auto suppliedRequest = arguments.value("request").toObject().toVariantMap();
    const auto suppliedCheck = arguments.value("request").toObject().value("fieldCheck").toObject();
    const bool sourceCheckRequest =
        origin == Origin::Local && !suppliedRequest.isEmpty() &&
        suppliedRequest.value("measurementId").toString() == measurementId &&
        suppliedRequest.value("confirmedUnvalidated").toBool() &&
        suppliedCheck.value("captureId").toString() == measurementId &&
        suppliedCheck.value("phase").toString() == QLatin1String("pre") &&
        arguments.value("request").toObject().value("points").toArray().size() == 1;
    if (sourceCheckRequest)
        request = suppliedRequest;
    else if (arguments.contains("request"))
        return commandFailed(tr("The supplied recording request is invalid."));
    else if (!m_workspace->validateRecordingRequest(measurementId, request))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    if (!m_worker->startRecording(request))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    return commandPending();
}

CommandResult Commands::commandStopRecording(const QJsonObject& arguments)
{
    const auto measurementId = argString(arguments, "measurementId");
    const auto recording = m_worker->recordingFor(measurementId);
    if (!confirmed(arguments))
        return commandFailed(tr("Stopping a recording requires explicit confirmation."));
    if (QUuid(measurementId).isNull() || !recording.fresh || recording.measurementId != measurementId ||
        recording.state != "recording")
        return commandFailed(tr("A fresh recording status for the targeted measurement is required."));
    if (!m_worker->stopRecording(measurementId))
        return commandFailed(commandError(tr("The measurement action could not be completed.")));
    return commandPending();
}

CommandResult Commands::commandImportRecordedMeasurement(const QJsonObject& arguments)
{
    const auto measurementId = argString(arguments, "measurementId");
    const auto recording = m_worker->recordingFor(measurementId);
    if (!recording.fresh || recording.measurementId != measurementId ||
        !QStringList{"stopped", "incomplete", "interrupted"}.contains(recording.state) || recording.directory.isEmpty())
        return commandFailed(tr("A fresh, ended server recording is required."));
    return m_workspace->importRecordedMeasurement(measurementId, recording.directory)
               ? commandCompleted()
               : commandFailed(commandError(tr("The measurement action could not be completed.")));
}

CommandResult Commands::commandSetLocationEnabled(const QJsonObject& arguments)
{
    if (!arguments.value("enabled").isBool())
        return commandFailed(tr("Select whether to enable the measured correction."));
    const auto result =
        m_workspace->setLocationEnabled(argString(arguments, "measurementPointId"),
                                        arguments.value("enabled").toBool());
    return result.isEmpty() ? commandFailed(commandError(tr("The measurement action could not be completed.")))
                            : commandCompleted(QJsonObject::fromVariantMap(result));
}


} // namespace control
