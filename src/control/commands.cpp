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
    }
    syncRecordingObservations();
}

Commands::~Commands()
{
    if (!m_worker)
        return;
    for (const auto& measurementId : std::as_const(m_observedRecordings))
        m_worker->releaseRecording(measurementId, QStringLiteral("commands-recording-verification"));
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
    for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it)
        checks.insert(it.key(), QJsonObject{{"measurementPointId", it->measurementPointId}, {"phase", it->phase}});
    return checks;
}

QSet<QString> Commands::activeCheckIds() const
{
    QSet<QString> ids;
    for (auto it = m_acousticChecks.cbegin(); it != m_acousticChecks.cend(); ++it)
        ids.insert(it.key());
    return ids;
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
        "inspectGuidedCheck",
        "recordGuidedCheck",
        "prepareAcousticCheck",
        "startSourceAcousticCheck",
        "inspectSourceAcousticCheck",
        "applySourceAcousticGain",
        "confirmSourceCalibration",
        "prepareLocationCheck",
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
                                         "startSourceAcousticCheck",
                                         "startRecording",
                                         "stopRecording",
                                         "importRecordedMeasurement"};
    const QSet<QString> remoteCheckOperations{"inspectCapturedCheck", "recordCapturedCheck", "inspectLocation",
                                              "applyLocation"};
    if (!m_worker && (workerOperations.contains(operation) ||
                      (origin == Origin::Remote && remoteCheckOperations.contains(operation))))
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
    if (operation == "inspectCapturedCheck" || operation == "recordCapturedCheck") {
        if (origin == Origin::Local) {
            const auto measurementPointId = argString(arguments, "measurementPointId");
            const auto directory = argString(arguments, "directory");
            const auto post = arguments.value("post").toBool();
            if (operation == "inspectCapturedCheck")
                return payload(m_workspace->inspectGuidedCheck(measurementPointId, directory, post));
            return boolean(m_workspace->recordGuidedCheck(measurementPointId, directory,
                                                          argString(arguments, "expectedDigest"), post));
        }
        return commandCapturedCheck(operation, arguments);
    }
    if (operation == "inspectGuidedCheck")
        return payload(m_workspace->inspectGuidedCheck(argString(arguments, "measurementPointId"),
                                                       argString(arguments, "directory"),
                                                       arguments.value("post").toBool()));
    if (operation == "recordGuidedCheck")
        return boolean(m_workspace->recordGuidedCheck(
            argString(arguments, "measurementPointId"), argString(arguments, "directory"),
            argString(arguments, "expectedDigest"), arguments.value("post").toBool()));
    if (operation == "prepareAcousticCheck")
        return payload(m_workspace->prepareAcousticCheck(
            argString(arguments, "measurementPointId"), argString(arguments, "phase"),
            arguments.value("referenceDb").toDouble(), arguments.value("frequencyHz").toDouble(),
            arguments.value("durationSeconds").toInt()));
    if (operation == "startSourceAcousticCheck")
        return commandStartSourceAcousticCheck(arguments);
    if (operation == "inspectSourceAcousticCheck")
        return payload(m_workspace->inspectSourceAcousticCheck(argString(arguments, "sourceId"),
                                                               argString(arguments, "captureId")));
    if (operation == "applySourceAcousticGain")
        return boolean(
            m_workspace->applySourceAcousticGain(argString(arguments, "sourceId"), argString(arguments, "captureId"),
                                                 argString(arguments, "expectedDigest"), confirmed(arguments)));
    if (operation == "confirmSourceCalibration")
        return boolean(m_workspace->confirmSourceCalibration(argString(arguments, "sourceId"),
                                                             argString(arguments, "captureId"),
                                                             argString(arguments, "expectedDigest")));
    if (operation == "applyCapturedGain") {
        return payload(m_workspace->applyCapturedGain(argString(arguments, "measurementPointId"),
                                                      argString(arguments, "checkId"), confirmed(arguments)));
    }
    if (operation == "captureLocation")
        return commandCaptureLocation(arguments);
    if (operation == "prepareLocationCheck")
        return payload(m_workspace->prepareLocationCheck(
            argString(arguments, "measurementPointId"), argString(arguments, "position"),
            argString(arguments, "locationName"), arguments.value("durationSeconds").toInt(),
            arguments.value("signalSettings").toObject(), argString(arguments, "baselineId")));
    if (operation == "inspectLocation" || operation == "applyLocation") {
        if (origin == Origin::Local) {
            const auto result =
                operation == "inspectLocation"
                    ? m_workspace->inspectLocationCheck(argString(arguments, "measurementPointId"),
                                                        argString(arguments, "captureId"))
                    : m_workspace->applyCapturedLocation(argString(arguments, "measurementPointId"),
                                                         argString(arguments, "baselineId"),
                                                         argString(arguments, "targetId"), confirmed(arguments));
            return result.isEmpty() ? commandFailed(commandError(tr("The measurement action could not be completed.")))
                                    : commandCompleted(result);
        }
        return commandLocationCheck(operation, arguments);
    }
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
