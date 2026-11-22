#include "workspaceproxy.h"

#include "workspace.h"
#include "math/locationcorrection.h"
#include "worker/workerclient.h"

namespace soundlevel {

QVariantMap WorkspaceProxy::inspectCapturedCheck(const QString &sessionPointId, const QString &checkSessionId,
                                                 const QString &directory, bool post)
{
    return runPayload(QStringLiteral("inspectCapturedCheck"),
                      {{"pointId", sessionPointId}, {"checkSessionId", checkSessionId},
                       {"directory", directory}, {"post", post}},
                      [this, sessionPointId, directory, post]() {
                          return m_workspace->inspectGuidedCheck(sessionPointId, directory, post);
                      });
}

bool WorkspaceProxy::recordCapturedCheck(const QString &sessionPointId, const QString &checkSessionId,
                                         const QString &directory, const QString &expectedDigest, bool post)
{
    return runCommand(QStringLiteral("recordCapturedCheck"),
                      {{"pointId", sessionPointId}, {"checkSessionId", checkSessionId},
                       {"directory", directory}, {"expectedDigest", expectedDigest}, {"post", post}},
                      [this, sessionPointId, directory, expectedDigest, post]() {
                          return m_workspace->recordGuidedCheck(sessionPointId, directory, expectedDigest, post);
                      });
}

QVariantMap WorkspaceProxy::inspectGuidedCheck(const QString &sessionPointId, const QString &directory, bool post)
{
    return runPayload(QStringLiteral("inspectGuidedCheck"),
                      {{"pointId", sessionPointId}, {"directory", directory}, {"post", post}},
                      [this, sessionPointId, directory, post]() {
                          return m_workspace->inspectGuidedCheck(sessionPointId, directory, post);
                      }, true);
}

bool WorkspaceProxy::recordGuidedCheck(const QString &sessionPointId, const QString &directory,
                                          const QString &expectedDigest, bool post)
{
    return runCommand(QStringLiteral("recordGuidedCheck"),
                      {{"pointId", sessionPointId}, {"directory", directory},
                       {"expectedDigest", expectedDigest}, {"post", post}},
                      [this, sessionPointId, directory, expectedDigest, post]() {
                          return m_workspace->recordGuidedCheck(sessionPointId, directory, expectedDigest, post);
                      }, true);
}

QVariantMap WorkspaceProxy::prepareAcousticCheck(const QString &sessionPointId, const QString &phase,
                                                 double referenceDb, double frequencyHz, int durationSeconds)
{
    return runPayload(QStringLiteral("prepareAcousticCheck"),
                      {{"pointId", sessionPointId}, {"phase", phase}, {"referenceDb", referenceDb},
                       {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds}},
                      [this, sessionPointId, phase, referenceDb, frequencyHz, durationSeconds]() {
                          return m_workspace->prepareAcousticCheck(sessionPointId, phase, referenceDb,
                                                                   frequencyHz, durationSeconds);
                      }, true);
}

QString WorkspaceProxy::captureCheck(const QString &sessionPointId, const QString &phase,
                                     double referenceDb, double frequencyHz, int durationSeconds)
{
    runCommand(QStringLiteral("captureCheck"),
               {{"pointId", sessionPointId}, {"phase", phase}, {"referenceDb", referenceDb},
                {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds},
                {"confirmed", true}},
               [this, sessionPointId, phase, referenceDb, frequencyHz, durationSeconds]() {
                   if (!m_worker) {
                       setError(tr("The measurement worker is unavailable."));
                       return false;
                   }
                   const auto request = m_workspace->prepareAcousticCheck(
                       sessionPointId, phase, referenceDb, frequencyHz, durationSeconds);
                   return !request.value("sessionId").toString().isEmpty() &&
                       m_worker->startRecording(request);
               });
    return m_lastRequestId;
}

QVariantMap WorkspaceProxy::prepareSourceAcousticCheck(const QString &sourceId, double referenceDb,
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

QVariantMap WorkspaceProxy::inspectSourceAcousticCheck(const QString &sourceId, const QString &captureId)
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

QVariantMap WorkspaceProxy::applyCapturedGain(const QString &sessionPointId, const QString &checkId,
                                              bool confirmed)
{
    return runPayload(QStringLiteral("applyCapturedGain"),
                      {{"pointId", sessionPointId}, {"checkId", checkId}, {"confirmed", confirmed}},
                      [this, sessionPointId, checkId, confirmed]() {
                          return m_workspace->applyCapturedGain(sessionPointId, checkId, confirmed);
                      });
}

QVariantMap WorkspaceProxy::prepareLocationCheck(const QString &sessionPointId, const QString &position,
                                                 const QString &locationName, int durationSeconds,
                                                 const QVariantMap &signalSettings, const QString &baselineId)
{
    return runPayload(QStringLiteral("prepareLocationCheck"),
                      {{"pointId", sessionPointId}, {"position", position},
                       {"locationName", locationName}, {"durationSeconds", durationSeconds},
                       {"signalSettings", signalSettings}, {"baselineId", baselineId}},
                      [this, sessionPointId, position, locationName, durationSeconds, signalSettings,
                       baselineId]() {
                          return m_workspace->prepareLocationCheck(sessionPointId, position, locationName,
                                                                   durationSeconds, signalSettings, baselineId);
                      }, true);
}

QString WorkspaceProxy::captureLocation(const QString &sessionPointId, const QString &position,
                                        const QString &locationName, int durationSeconds,
                                        const QVariantMap &signalSettings, const QString &baselineId)
{
    runCommand(QStringLiteral("captureLocation"),
               {{"pointId", sessionPointId}, {"position", position}, {"locationName", locationName},
                {"durationSeconds", durationSeconds}, {"signalSettings", signalSettings},
                {"baselineId", baselineId}},
               [this, sessionPointId, position, locationName, durationSeconds, signalSettings, baselineId]() {
                   if (!m_worker) {
                       setError(tr("The measurement worker is unavailable."));
                       return false;
                   }
                   const auto request = m_workspace->prepareLocationCheck(
                       sessionPointId, position, locationName, durationSeconds, signalSettings, baselineId);
                   return !request.value("sessionId").toString().isEmpty() &&
                       m_worker->startRecording(request);
               });
    return m_lastRequestId;
}

QVariantMap WorkspaceProxy::inspectLocationCheck(const QString &sessionPointId, const QString &captureId)
{
    return runPayload(QStringLiteral("inspectLocation"),
                      {{"pointId", sessionPointId}, {"captureId", captureId}},
                      [this, sessionPointId, captureId]() {
                          return m_workspace->inspectLocationCheck(sessionPointId, captureId);
                      });
}

bool WorkspaceProxy::applyCapturedLocation(const QString &sessionPointId, const QString &baselineId,
                                              const QString &targetId, bool confirmed)
{
    return runCommand(QStringLiteral("applyLocation"),
                      {{"pointId", sessionPointId}, {"baselineId", baselineId},
                       {"targetId", targetId}, {"confirmed", confirmed}},
                      [this, sessionPointId, baselineId, targetId, confirmed]() {
                          return !m_workspace->applyCapturedLocation(sessionPointId, baselineId, targetId,
                                                                     confirmed).isEmpty();
                      });
}

LocationTransferPreview WorkspaceProxy::locationTransferPreview(const QVariantMap &baseline,
                                                                 const QVariantMap &target) const
{
    const auto bandsOf = [](const QVariantMap &capture) {
        return LocationCorrection::bandsFromJson(
            QJsonArray::fromVariantList(capture.value("spectrum").toList()));
    };
    const auto monitoring = bandsOf(baseline), measured = bandsOf(target);
    LocationCorrection correction;
    correction.enabled = true;
    correction.method = QStringLiteral("transfer");
    correction.bands = LocationCorrection::transfer(monitoring, measured);
    LocationTransferPreview preview;
    if (!correction.valid())
        return preview;
    preview.available = true;
    preview.correctionA = correction.correctionDb(Weighting::A);
    preview.correctionB = correction.correctionDb(Weighting::B);
    preview.correctionC = correction.correctionDb(Weighting::C);
    preview.correctionZ = correction.correctionDb(Weighting::Z);
    preview.randomErrorDb = LocationCorrection::transferErrorDb(monitoring, measured);
    preview.bandCount = int(correction.bands.size());
    return preview;
}

bool WorkspaceProxy::setLocationEnabled(const QString &sessionPointId, bool enabled)
{
    return runCommand(QStringLiteral("setLocationEnabled"),
                      {{"pointId", sessionPointId}, {"enabled", enabled}},
                      [this, sessionPointId, enabled]() {
                          return !m_workspace->setLocationEnabled(sessionPointId, enabled).isEmpty();
                      });
}

} // namespace soundlevel
