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

Commands::Commands(workspace::Workspace* workspace, worker::WorkerClient* worker, std::shared_ptr<SourceList> sources,
                   std::shared_ptr<Generator> generator, QObject* parent)
    : QObject(parent), m_workspace(workspace), m_worker(worker), m_sources(std::move(sources)),
      m_generator(std::move(generator))
{
    if (m_workspace) {
        connect(m_workspace, &workspace::Workspace::readyChanged, this, &Commands::syncRecordingObservations);
        connect(m_workspace, &workspace::Workspace::measurementsChanged, this, &Commands::syncRecordingObservations);
    }
    if (m_worker) {
        connect(m_worker, &worker::WorkerClient::connectionStateChanged, this, &Commands::syncRecordingObservations);
        connect(m_worker, &worker::WorkerClient::statusChanged, this, &Commands::syncRecordingObservations);
        connect(m_worker, &worker::WorkerClient::recordingsChanged, this, &Commands::syncRecordingObservations);
        connect(m_worker, &worker::WorkerClient::connectionStateChanged, this, &Commands::releaseTerminalCheckCaptures);
        connect(m_worker, &worker::WorkerClient::statusChanged, this, &Commands::releaseTerminalCheckCaptures);
        connect(m_worker, &worker::WorkerClient::recordingsChanged, this, &Commands::releaseTerminalCheckCaptures);
    }
    syncRecordingObservations();
}

Commands::~Commands()
{
    if (!m_worker)
        return;
    for (const auto& measurementId : std::as_const(m_observedRecordings))
        m_worker->releaseRecording(measurementId, QStringLiteral("commands-recording-verification"));
    for (auto it = m_checkCaptures.cbegin(); it != m_checkCaptures.cend(); ++it)
        m_worker->releaseRecording(it.key(), QStringLiteral("host-check-captures"));
}

void Commands::setDeviceListProvider(std::function<audio::DeviceInfo::List()> provider)
{
    m_deviceListProvider = std::move(provider);
}

audio::DeviceInfo::List Commands::devices() const
{
    return m_deviceListProvider ? m_deviceListProvider() : audio::Client::getInstance()->getDeviceList();
}

QString Commands::commandError(const QString& fallback) const
{
    if (m_worker && !m_worker->lastError().isEmpty())
        return m_worker->lastError();
    if (m_workspace && !m_workspace->lastError().isEmpty())
        return m_workspace->lastError();
    return fallback;
}

QJsonObject Commands::checkSnapshots() const
{
    QJsonObject checks;
    for (auto it = m_checkCaptures.cbegin(); it != m_checkCaptures.cend(); ++it) {
        if (it->kind != CheckCaptureKind::SourceAcoustic)
            checks.insert(it.key(), QJsonObject{{"measurementPointId", it->subjectId}, {"phase", it->phase}});
    }
    return checks;
}

std::optional<CommandResult> Commands::remoteDenial(const QString& operation)
{
    static const QSet<QString> remoteDenied{
        "ensureDefaultJob",
        "saveReportLayout",
        "deleteReportLayout",
        "updatePoint",
        "deletePoint",
        "renameMeasurement",
        "recordingScaleSuggestion",
        "recordingRequest",
        "startSourceAcousticCheck",
        "inspectSourceAcousticCheck",
        "applySourceAcousticGain",
        "confirmSourceCalibration",
        "clippingEvents",
        "recordOperatorAnnotation",
        "operatorAnnotations",
        "assessRecording",
    };
    if (operation == "deleteJob" || operation == "deleteMeasurement")
        return commandDenied(tr("Measurements and jobs must be deleted locally on the measurement host."));
    if (operation == "saveReportLayout" || operation == "deleteReportLayout")
        return commandDenied(tr("Report layouts must be changed locally on the measurement host."));
    if (remoteDenied.contains(operation))
        return commandDenied(tr("This operation is not permitted remotely."));
    return std::nullopt;
}

CommandResult Commands::execute(const QString& operation, const QJsonObject& arguments, Origin origin)
{
    if (origin == Origin::Remote)
        if (const auto denial = remoteDenial(operation))
            return *denial;
    if (!m_workspace && operation != "setGenerator" && operation != "setSource")
        return commandFailed(tr("The measurement workspace is unavailable."));
    const QSet<QString> workerOperations{"setGenerator",
                                         "setSource",
                                         "captureCheck",
                                         "captureLocation",
                                         "releaseCheckCapture",
                                         "startSourceAcousticCheck",
                                         "inspectCapturedCheck",
                                         "recordCapturedCheck",
                                         "inspectSourceAcousticCheck",
                                         "applySourceAcousticGain",
                                         "confirmSourceCalibration",
                                         "inspectLocation",
                                         "applyLocation",
                                         "startRecording",
                                         "stopRecording",
                                         "importRecordedMeasurement"};
    if (!m_worker && workerOperations.contains(operation))
        return commandFailed(tr("The measurement worker is unavailable."));

    const auto boolean = [this](bool ok) {
        return ok ? commandCompleted()
                  : commandFailed(commandError(tr("The measurement action could not be completed.")));
    };
    const auto payload = [this](const QJsonObject& result) {
        const auto error = result.value("error").toString();
        if (!error.isEmpty())
            return CommandResult{CommandState::Failed, error, result};
        return result.isEmpty() ? commandFailed(commandError(tr("The measurement action could not be completed.")))
                                : commandCompleted(result);
    };

    if (operation == "setGenerator")
        return commandSetGenerator(arguments);
    if (operation == "setSource")
        return commandSetSource(arguments);
    if (operation == "ensureDefaultJob")
        return boolean(m_workspace->ensureDefaultJob());
    if (operation == "createJob")
        return commandCreateJob(arguments);
    if (operation == "renameJob")
        return boolean(m_workspace->renameJob(argString(arguments, "jobId"), argString(arguments, "name")));
    if (operation == "updateJobDetails")
        return boolean(m_workspace->updateJobDetails(argString(arguments, "jobId"), argString(arguments, "venue"),
                                                     argString(arguments, "client")));
    if (operation == "updateJobProfile")
        return boolean(m_workspace->updateJobProfile(argString(arguments, "jobId"), argString(arguments, "profileId"),
                                                     arguments.value("assessmentRules").toArray(),
                                                     argString(arguments, "rationale")));
    if (operation == "saveProfile")
        return commandSaveProfile(arguments);
    if (operation == "deleteProfile")
        return boolean(m_workspace->deleteProfile(argString(arguments, "profileId")));
    if (operation == "saveReportLayout") {
        const auto id = m_workspace->saveReportLayout(arguments.value("layout").toObject());
        return id.isEmpty() ? commandFailed(commandError(tr("The report layout could not be saved.")))
                            : commandCompleted(QJsonObject{{"layoutId", id}});
    }
    if (operation == "deleteReportLayout")
        return boolean(m_workspace->deleteReportLayout(argString(arguments, "layoutId")));
    if (operation == "addPoint")
        return commandAddPoint(arguments, origin);
    if (operation == "updatePoint")
        return boolean(m_workspace->updatePoint(argString(arguments, "jobId"), argString(arguments, "jobPointId"),
                                                argString(arguments, "name"), argString(arguments, "sourceId"),
                                                arguments.value("chain").toObject()));
    if (operation == "deletePoint")
        return boolean(m_workspace->deletePoint(argString(arguments, "jobId"), argString(arguments, "jobPointId")));
    if (operation == "updateAudienceLocation")
        return boolean(m_workspace->updateAudienceLocation(argString(arguments, "jobId"),
                                                           argString(arguments, "jobPointId"),
                                                           arguments.value("location").toObject()));
    if (operation == "archiveDraft")
        return boolean(m_workspace->archiveDraft(argString(arguments, "jobId")));
    if (operation == "prepareMeasurement")
        return commandPrepareMeasurement(arguments);
    if (operation == "renameMeasurement")
        return boolean(
            m_workspace->renameMeasurement(argString(arguments, "measurementId"), argString(arguments, "displayName")));
    if (operation == "cancelPreparation")
        return boolean(
            m_workspace->cancelPreparation(argString(arguments, "measurementId"), argString(arguments, "reason")));
    if (operation == "prepareRecording")
        return commandPrepareRecording(arguments);
    if (operation == "importRecordedMeasurement")
        return commandImportRecordedMeasurement(arguments);
    if (operation == "recordingScaleSuggestion")
        return payload(m_workspace->recordingScaleSuggestion(argString(arguments, "measurementPointId")));
    if (operation == "recordingRequest")
        return payload(m_workspace->recordingRequest(argString(arguments, "measurementId")));
    if (operation == "startRecording")
        return commandStartRecording(arguments);
    if (operation == "stopRecording")
        return commandStopRecording(arguments);
    if (operation == "captureCheck")
        return commandCaptureCheck(arguments);
    if (operation == "releaseCheckCapture")
        return commandReleaseCheckCapture(arguments);
    if (operation == "inspectCapturedCheck" || operation == "recordCapturedCheck")
        return commandCapturedCheck(operation, arguments);
    if (operation == "startSourceAcousticCheck")
        return commandStartSourceAcousticCheck(arguments);
    if (operation == "inspectSourceAcousticCheck" || operation == "applySourceAcousticGain" ||
        operation == "confirmSourceCalibration")
        return commandSourceAcousticCheck(operation, arguments);
    if (operation == "applyCapturedGain") {
        return payload(m_workspace->applyCapturedGain(argString(arguments, "measurementPointId"),
                                                      argString(arguments, "checkId"), confirmed(arguments)));
    }
    if (operation == "captureLocation")
        return commandCaptureLocation(arguments);
    if (operation == "inspectLocation" || operation == "applyLocation")
        return commandLocationCheck(operation, arguments);
    if (operation == "setLocationEnabled")
        return commandSetLocationEnabled(arguments);
    if (operation == "deleteJob")
        return boolean(m_workspace->deleteJob(argString(arguments, "jobId")));
    if (operation == "deleteMeasurement")
        return boolean(m_workspace->deleteMeasurement(argString(arguments, "measurementId")));
    if (operation == "clippingEvents")
        return payload(m_workspace->clippingEvents(argString(arguments, "measurementId"),
                                                   argString(arguments, "measurementPointId")));
    if (operation == "recordOperatorAnnotation")
        return boolean(m_workspace->recordOperatorAnnotation(
            argString(arguments, "measurementId"), argString(arguments, "measurementPointId"),
            argString(arguments, "sampleFrame"), argString(arguments, "author"), argString(arguments, "category"),
            argString(arguments, "text")));
    if (operation == "operatorAnnotations")
        return payload(m_workspace->operatorAnnotations(argString(arguments, "measurementId"),
                                                        arguments.value("offset").toInt(),
                                                        arguments.value("limit").toInt()));
    if (operation == "assessRecording") {
        const auto id = argString(arguments, "measurementId");
        QList<workspace::RecordingPoint> points;
        if (arguments.contains("points")) {
            const auto supplied = arguments.value("points").toArray();
            points.reserve(supplied.size());
            for (const auto& point : supplied)
                points.append(workspace::RecordingPoint::fromJson(point.toObject()));
        } else if (m_worker) {
            points = m_worker->recordingFor(id).points;
        }
        return payload(m_workspace->assessRecording(id, points, arguments.value("live").toBool()).toJson());
    }

    return origin == Origin::Remote ? commandDenied(tr("This operation is not permitted remotely."))
                                    : commandFailed(tr("Unknown command: %1.").arg(operation));
}

} // namespace control
