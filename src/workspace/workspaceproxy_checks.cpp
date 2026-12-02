#include "workspaceproxy.h"

#include "workspace.h"
#include "math/locationcorrection.h"
#include "worker/workerclient.h"

#include <cmath>

namespace workspace {

QVariant WorkspaceProxy::inspectCapturedCheck(const QString &measurementPointId, const QString &captureId,
                                                 const QString &directory, bool post)
{
    return runPayload(QStringLiteral("inspectCapturedCheck"),
                      {{"measurementPointId", measurementPointId}, {"captureId", captureId},
                       {"directory", directory}, {"post", post}},
                      [this, measurementPointId, directory, post]() {
                          return m_workspace->inspectGuidedCheck(measurementPointId, directory, post);
                      });
}

bool WorkspaceProxy::recordCapturedCheck(const QString &measurementPointId, const QString &captureId,
                                         const QString &directory, const QString &expectedDigest, bool post)
{
    return runCommand(QStringLiteral("recordCapturedCheck"),
                      {{"measurementPointId", measurementPointId}, {"captureId", captureId},
                       {"directory", directory}, {"expectedDigest", expectedDigest}, {"post", post}},
                      [this, measurementPointId, directory, expectedDigest, post]() {
                          return m_workspace->recordGuidedCheck(measurementPointId, directory, expectedDigest, post);
                      });
}

QVariant WorkspaceProxy::inspectGuidedCheck(const QString &measurementPointId, const QString &directory, bool post)
{
    return runPayload(QStringLiteral("inspectGuidedCheck"),
                      {{"measurementPointId", measurementPointId}, {"directory", directory}, {"post", post}},
                      [this, measurementPointId, directory, post]() {
                          return m_workspace->inspectGuidedCheck(measurementPointId, directory, post);
                      }, true);
}

bool WorkspaceProxy::recordGuidedCheck(const QString &measurementPointId, const QString &directory,
                                          const QString &expectedDigest, bool post)
{
    return runCommand(QStringLiteral("recordGuidedCheck"),
                      {{"measurementPointId", measurementPointId}, {"directory", directory},
                       {"expectedDigest", expectedDigest}, {"post", post}},
                      [this, measurementPointId, directory, expectedDigest, post]() {
                          return m_workspace->recordGuidedCheck(measurementPointId, directory, expectedDigest, post);
                      }, true);
}

QVariant WorkspaceProxy::prepareAcousticCheck(const QString &measurementPointId, const QString &phase,
                                                 double referenceDb, double frequencyHz, int durationSeconds)
{
    return runPayload(QStringLiteral("prepareAcousticCheck"),
                      {{"measurementPointId", measurementPointId}, {"phase", phase}, {"referenceDb", referenceDb},
                       {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds}},
                      [this, measurementPointId, phase, referenceDb, frequencyHz, durationSeconds]() {
                          return m_workspace->prepareAcousticCheck(measurementPointId, phase, referenceDb,
                                                                   frequencyHz, durationSeconds);
                      }, true);
}

QString WorkspaceProxy::captureCheck(const QString &measurementPointId, const QString &phase,
                                     double referenceDb, double frequencyHz, int durationSeconds)
{
    runCommand(QStringLiteral("captureCheck"),
               {{"measurementPointId", measurementPointId}, {"phase", phase}, {"referenceDb", referenceDb},
                {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds},
                {"confirmed", true}},
               [this, measurementPointId, phase, referenceDb, frequencyHz, durationSeconds]() {
                   if (!m_worker) {
                       setError(tr("The measurement worker is unavailable."));
                       return false;
                   }
                   const auto request = m_workspace->prepareAcousticCheck(
                       measurementPointId, phase, referenceDb, frequencyHz, durationSeconds);
                   return !request.value("measurementId").toString().isEmpty() &&
                       m_worker->startRecording(request);
               });
    return m_lastRequestId;
}

QVariant WorkspaceProxy::prepareSourceAcousticCheck(const QString &sourceId, double referenceDb,
                                                       double frequencyHz, int durationSeconds)
{
    return runPayload(QStringLiteral("prepareSourceAcousticCheck"),
                      {{"sourceId", sourceId}, {"referenceDb", referenceDb},
                       {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds}},
                      [this, sourceId, referenceDb, frequencyHz, durationSeconds]() {
                          return m_workspace->prepareSourceAcousticCheck(sourceId, referenceDb,
                                                                         frequencyHz, durationSeconds);
                      }, true);
}

QVariant WorkspaceProxy::inspectSourceAcousticCheck(const QString &sourceId, const QString &captureId)
{
    return runPayload(QStringLiteral("inspectSourceAcousticCheck"),
                      {{"sourceId", sourceId}, {"captureId", captureId}},
                      [this, sourceId, captureId]() {
                          return m_workspace->inspectSourceAcousticCheck(sourceId, captureId);
                      }, true);
}

bool WorkspaceProxy::applySourceAcousticGain(const QString &sourceId, const QString &captureId,
                                                const QString &expectedDigest, bool confirmed)
{
    return runCommand(QStringLiteral("applySourceAcousticGain"),
                      {{"sourceId", sourceId}, {"captureId", captureId},
                       {"expectedDigest", expectedDigest}, {"confirmed", confirmed}},
                      [this, sourceId, captureId, expectedDigest, confirmed]() {
                          return m_workspace->applySourceAcousticGain(sourceId, captureId, expectedDigest, confirmed);
                      }, true);
}

bool WorkspaceProxy::confirmSourceCalibration(const QString &sourceId, const QString &captureId,
                                              const QString &expectedDigest)
{
    return runCommand(QStringLiteral("confirmSourceCalibration"),
                      {{"sourceId", sourceId}, {"captureId", captureId}, {"expectedDigest", expectedDigest}},
                      [this, sourceId, captureId, expectedDigest]() {
                          return m_workspace->confirmSourceCalibration(sourceId, captureId, expectedDigest);
                      }, true);
}

QVariant WorkspaceProxy::applyCapturedGain(const QString &measurementPointId, const QString &checkId,
                                              bool confirmed)
{
    return runPayload(QStringLiteral("applyCapturedGain"),
                      {{"measurementPointId", measurementPointId}, {"checkId", checkId}, {"confirmed", confirmed}},
                      [this, measurementPointId, checkId, confirmed]() {
                          return m_workspace->applyCapturedGain(measurementPointId, checkId, confirmed);
                      });
}

QVariant WorkspaceProxy::prepareLocationCheck(const QString &measurementPointId, const QString &position,
                                                 const QString &locationName, int durationSeconds,
                                                 const QVariantMap &signalSettings, const QString &baselineId)
{
    return runPayload(QStringLiteral("prepareLocationCheck"),
                      {{"measurementPointId", measurementPointId}, {"position", position},
                       {"locationName", locationName}, {"durationSeconds", durationSeconds},
                       {"signalSettings", signalSettings}, {"baselineId", baselineId}},
                      [this, measurementPointId, position, locationName, durationSeconds, signalSettings,
                       baselineId]() {
                          return m_workspace->prepareLocationCheck(measurementPointId, position, locationName,
                                                                   durationSeconds, signalSettings, baselineId);
                      }, true);
}

QString WorkspaceProxy::captureLocation(const QString &measurementPointId, const QString &position,
                                        const QString &locationName, int durationSeconds,
                                        const QVariantMap &signalSettings, const QString &baselineId)
{
    runCommand(QStringLiteral("captureLocation"),
               {{"measurementPointId", measurementPointId}, {"position", position}, {"locationName", locationName},
                {"durationSeconds", durationSeconds}, {"signalSettings", signalSettings},
                {"baselineId", baselineId}},
               [this, measurementPointId, position, locationName, durationSeconds, signalSettings, baselineId]() {
                   if (!m_worker) {
                       setError(tr("The measurement worker is unavailable."));
                       return false;
                   }
                   const auto request = m_workspace->prepareLocationCheck(
                       measurementPointId, position, locationName, durationSeconds, signalSettings, baselineId);
                   return !request.value("measurementId").toString().isEmpty() &&
                       m_worker->startRecording(request);
               });
    return m_lastRequestId;
}

LocationCheckCapture LocationCheckCapture::fromVariantMap(const QVariantMap &capture)
{
    const auto position = capture.value("position").toString();
    const auto captureId = capture.value("captureId").toString();
    bool hasA = false;
    bool hasC = false;
    const auto leqA = capture.value("leqADb").toDouble(&hasA);
    const auto leqC = capture.value("leqCDb").toDouble(&hasC);
    const auto spectrum = QJsonArray::fromVariantList(capture.value("spectrum").toList());
    if (captureId.isEmpty() || (position != QLatin1String("measurement") && position != QLatin1String("target")) ||
        !hasA || !hasC || !std::isfinite(leqA) || !std::isfinite(leqC) || spectrum.isEmpty())
        return {};
    return {captureId, position == QLatin1String("measurement"), capture.value("locationName").toString(),
            leqA, leqC, spectrum};
}

LocationCheckCapture WorkspaceProxy::inspectLocationCheck(const QString &measurementPointId, const QString &captureId)
{
    return LocationCheckCapture::fromVariantMap(runPayload(QStringLiteral("inspectLocation"),
        {{"measurementPointId", measurementPointId}, {"captureId", captureId}},
        [this, measurementPointId, captureId]() { return m_workspace->inspectLocationCheck(measurementPointId, captureId); }));
}

LocationCheckCapture WorkspaceProxy::locationCaptureFromReply(const QVariant &reply) const
{
    return LocationCheckCapture::fromVariantMap(reply.toMap());
}

bool WorkspaceProxy::applyCapturedLocation(const QString &measurementPointId, const QString &baselineId,
                                              const QString &targetId, bool confirmed)
{
    return runCommand(QStringLiteral("applyLocation"),
                      {{"measurementPointId", measurementPointId}, {"baselineId", baselineId},
                       {"targetId", targetId}, {"confirmed", confirmed}},
                      [this, measurementPointId, baselineId, targetId, confirmed]() {
                          return !m_workspace->applyCapturedLocation(measurementPointId, baselineId, targetId,
                                                                     confirmed).isEmpty();
                      });
}

LocationTransferPreview WorkspaceProxy::locationTransferPreview(const LocationCheckCapture &baseline,
                                                                 const LocationCheckCapture &target) const
{
    const auto monitoring = math::LocationCorrection::bandsFromJson(baseline.spectrum);
    const auto measured = math::LocationCorrection::bandsFromJson(target.spectrum);
    math::LocationCorrection correction;
    correction.enabled = true;
    correction.method = QStringLiteral("transfer");
    correction.bands = math::LocationCorrection::transfer(monitoring, measured);
    LocationTransferPreview preview;
    if (!correction.valid())
        return preview;
    preview.available = true;
    preview.correctionA = correction.correctionDb(Weighting::A);
    preview.correctionB = correction.correctionDb(Weighting::B);
    preview.correctionC = correction.correctionDb(Weighting::C);
    preview.correctionZ = correction.correctionDb(Weighting::Z);
    preview.randomErrorDb = math::LocationCorrection::transferErrorDb(monitoring, measured);
    preview.bandCount = int(correction.bands.size());
    return preview;
}

bool WorkspaceProxy::setLocationEnabled(const QString &measurementPointId, bool enabled)
{
    return runCommand(QStringLiteral("setLocationEnabled"),
                      {{"measurementPointId", measurementPointId}, {"enabled", enabled}},
                      [this, measurementPointId, enabled]() {
                          return !m_workspace->setLocationEnabled(measurementPointId, enabled).isEmpty();
                      });
}

} // namespace workspace
